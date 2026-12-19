// main.cpp
//
// PBMSI Benchmark Suite
//
// Benchmarks:
//   1. Classical Dynamic Programming LCS
//   2. Hunt-Szymanski LCS
//   3. Multi-word Bit-Parallel LCS
//   4. PBMSI: preprocessing-based parallel bit-mask substring index
//
// Compile:
//   g++ -O3 -march=native -pthread main.cpp -o benchmark
//
// C++20-compatible STL only.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <numeric>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace std;

namespace {

constexpr char DNA_BASES[4] = {'A', 'C', 'G', 'T'};

// Map DNA character to 0..3. Returns -1 for invalid characters.
inline int nucIndex(char c) {
    switch (c) {
        case 'A': return 0;
        case 'C': return 1;
        case 'G': return 2;
        case 'T': return 3;
        default:  return -1;
    }
}

// Portable popcount for uint64_t using GCC/Clang builtin.
inline int popcount64(uint64_t x) {
    return __builtin_popcountll(static_cast<unsigned long long>(x));
}

// Convert steady_clock duration to milliseconds.
inline double durationMs(chrono::steady_clock::duration d) {
    return chrono::duration<double, milli>(d).count();
}

// Resolve a requested thread count to a valid value.
// If requested <= 0, use hardware_concurrency capped at >= 1.
int resolveThreadCount(int requested) {
    unsigned int hw = thread::hardware_concurrency();
    int maxThreads = (hw == 0 ? 1 : static_cast<int>(hw));
    if (requested <= 0) return maxThreads;
    return min(requested, maxThreads);
}

} // namespace

// ---------------------------------------------------------------------------
// Basic data structures
// ---------------------------------------------------------------------------

struct Query {
    int l1, r1; // substring range in sequence 1, half-open [l1, r1)
    int l2, r2; // substring range in sequence 2, half-open [l2, r2)
};

struct Stats {
    double avg = 0.0;
    double median = 0.0;
    double min = 0.0;
    double max = 0.0;
    double stddev = 0.0;
    double total = 0.0;
    size_t n = 0;
};

struct AlgorithmResult {
    string algorithm;
    size_t length = 0;
    int threads = 1;
    double preprocessing_ms = 0.0;
    double query_ms = 0.0;
    double total_ms = 0.0;
    double memory_mb = 0.0;
    bool correct = true;
    size_t queries = 0;
    double queries_per_second = 0.0;
};

struct LengthTime {
    size_t length = 0;
    double dpAvg = 0.0;
    double hsAvg = 0.0;
    double bitAvg = 0.0;
    double pbAvg = 0.0;
};

struct SpeedupRow {
    int threads = 1;
    double runtime_ms = 0.0;
    double speedup = 1.0;
    double efficiency = 1.0;
};

// ---------------------------------------------------------------------------
// Workspaces to avoid repeated allocation in benchmarks
// ---------------------------------------------------------------------------

struct DPWorkspace {
    vector<uint16_t> table16;
    vector<int> tableInt;
};

struct HuntWorkspace {
    array<vector<int>, 4> occ;
    vector<int> tails;
};

struct BitParallelWorkspace {
    array<vector<uint64_t>, 4> masks;
    vector<uint64_t> state;
};

// ---------------------------------------------------------------------------
// 1. Classical Dynamic Programming LCS
// ---------------------------------------------------------------------------

// LCS by classical DP. For benchmark-sized substring queries it uses a full
// uint16_t DP table. For very large inputs it falls back to a two-row int DP
// to avoid allocation failure while preserving correctness.
int lcs_dp_view(string_view A, string_view B, DPWorkspace& ws) {
    if (A.empty() || B.empty()) return 0;

    // Use the shorter string as column dimension for better cache behavior.
    if (B.size() > A.size()) swap(A, B);

    const size_t m = A.size();
    const size_t n = B.size();

    constexpr size_t FULL_CELL_LIMIT = 20'000'000ULL;

    const bool canFull =
        (m <= numeric_limits<uint16_t>::max()) &&
        (n <= numeric_limits<uint16_t>::max()) &&
        ((m + 1) <= FULL_CELL_LIMIT / (n + 1));

    if (canFull) {
        const size_t cols = n + 1;
        const size_t cells = (m + 1) * cols;

        if (ws.table16.size() < cells) ws.table16.resize(cells);
        uint16_t* data = ws.table16.data();

        fill(data, data + cols, static_cast<uint16_t>(0));

        for (size_t i = 1; i <= m; ++i) {
            uint16_t* prev = data + (i - 1) * cols;
            uint16_t* cur = data + i * cols;
            cur[0] = 0;

            const char ca = A[i - 1];
            for (size_t j = 1; j <= n; ++j) {
                if (ca == B[j - 1]) {
                    cur[j] = static_cast<uint16_t>(prev[j - 1] + 1);
                } else {
                    cur[j] = max(prev[j], cur[j - 1]);
                }
            }
        }

        return static_cast<int>(data[m * cols + n]);
    }

    // Fallback: space-optimized DP for very large inputs.
    const size_t cols = n + 1;
    const size_t need = 2 * cols;
    if (ws.tableInt.size() < need) ws.tableInt.resize(need);

    int* row0 = ws.tableInt.data();
    int* row1 = ws.tableInt.data() + cols;

    fill(row0, row0 + cols, 0);

    for (size_t i = 1; i <= m; ++i) {
        row1[0] = 0;
        const char ca = A[i - 1];

        for (size_t j = 1; j <= n; ++j) {
            if (ca == B[j - 1]) {
                row1[j] = row0[j - 1] + 1;
            } else {
                row1[j] = max(row0[j], row1[j - 1]);
            }
        }

        swap(row0, row1);
    }

    return row0[n];
}

// Required public interface.
int lcs_dp(const string& A, const string& B) {
    DPWorkspace ws;
    return lcs_dp_view(string_view(A), string_view(B), ws);
}

// ---------------------------------------------------------------------------
// 2. Hunt-Szymanski LCS
// ---------------------------------------------------------------------------

// Hunt-Szymanski algorithm:
//   - Build occurrence lists for the second string.
//   - For each character in the first string, process matching positions in
//     decreasing order.
//   - Maintain LIS thresholds with binary search.
//
// Complexity: O((r + n) log n), where r is the number of matching pairs.
int lcs_hunt_view(string_view A, string_view B, HuntWorkspace& ws) {
    if (A.empty() || B.empty()) return 0;

    // Keep A as the shorter sequence for a smaller tails array.
    if (A.size() > B.size()) swap(A, B);

    for (auto& v : ws.occ) v.clear();

    const size_t approxPerChar = B.size() / 4 + 1;
    for (auto& v : ws.occ) {
        if (v.capacity() < approxPerChar) v.reserve(approxPerChar);
    }

    for (size_t j = 0; j < B.size(); ++j) {
        const int ci = nucIndex(B[j]);
        if (ci >= 0) ws.occ[ci].push_back(static_cast<int>(j));
    }

    ws.tails.clear();
    const size_t maxPossible = min(A.size(), B.size());
    if (ws.tails.capacity() < maxPossible) ws.tails.reserve(maxPossible);

    for (char ch : A) {
        const int ci = nucIndex(ch);
        if (ci < 0) continue;

        const vector<int>& positions = ws.occ[ci];

        // Decreasing position order is essential for Hunt-Szymanski.
        for (auto it = positions.rbegin(); it != positions.rend(); ++it) {
            const int pos = *it;
            auto lb = lower_bound(ws.tails.begin(), ws.tails.end(), pos);

            if (lb == ws.tails.end()) {
                ws.tails.push_back(pos);
                if (ws.tails.size() == maxPossible) {
                    return static_cast<int>(ws.tails.size());
                }
            } else {
                *lb = pos;
            }
        }
    }

    return static_cast<int>(ws.tails.size());
}

// Required public interface.
int lcs_hunt(const string& A, const string& B) {
    HuntWorkspace ws;
    return lcs_hunt_view(string_view(A), string_view(B), ws);
}

// ---------------------------------------------------------------------------
// 3. Bit-Parallel LCS core
// ---------------------------------------------------------------------------

// Multi-word bit-parallel LCS.
//
// For pattern P and text T:
//   S = 0
//   for c in T:
//       x = S | mask[c]
//       y = (S << 1) | 1
//       S = x & ~(x - y)
//   answer = popcount(S)
//
// The implementation supports arbitrary pattern lengths using vector<uint64_t>.
int bitParallelWithMasks(
    const array<vector<uint64_t>, 4>& masks,
    size_t patternLen,
    string_view text,
    vector<uint64_t>& state
) {
    if (patternLen == 0 || text.empty()) return 0;

    const size_t words = (patternLen + 63) / 64;

    if (state.size() != words) state.resize(words);
    fill(state.begin(), state.end(), 0ULL);

    const uint64_t lastMask =
        (patternLen & 63)
            ? ((1ULL << (patternLen & 63)) - 1ULL)
            : ~0ULL;

    for (char ch : text) {
        const int ci = nucIndex(ch);
        if (ci < 0) continue;

        const vector<uint64_t>& M = masks[ci];
        if (M.size() < words) continue;

        uint64_t borrow = 0;
        uint64_t carry = 1; // y = (S << 1) | 1

        for (size_t i = 0; i < words; ++i) {
            const uint64_t old = state[i];

            const uint64_t x = old | M[i];
            const uint64_t y = (old << 1) | carry;
            carry = old >> 63;

            const uint64_t bin = borrow;
            const uint64_t diff = x - y - bin;
            borrow = bin ? (x <= y) : (x < y);

            uint64_t next = x & ~diff;
            if (i == words - 1) next &= lastMask;

            state[i] = next;
        }
    }

    int ans = 0;
    for (uint64_t w : state) ans += popcount64(w);
    return ans;
}

// Bit-parallel LCS with per-call mask construction.
int lcs_bitparallel_view(string_view A, string_view B, BitParallelWorkspace& ws) {
    if (A.empty() || B.empty()) return 0;

    // Use the shorter string as the bit-vector pattern.
    if (A.size() > B.size()) swap(A, B);

    const size_t m = A.size();
    const size_t words = (m + 63) / 64;

    for (int c = 0; c < 4; ++c) {
        vector<uint64_t>& v = ws.masks[c];
        if (v.size() != words) v.resize(words);
        fill(v.begin(), v.end(), 0ULL);
    }

    for (size_t i = 0; i < m; ++i) {
        const int ci = nucIndex(A[i]);
        if (ci >= 0) {
            ws.masks[ci][i >> 6] |= (1ULL << (i & 63));
        }
    }

    return bitParallelWithMasks(ws.masks, m, B, ws.state);
}

// Required public interface.
int lcs_bitparallel(const string& A, const string& B) {
    BitParallelWorkspace ws;
    return lcs_bitparallel_view(string_view(A), string_view(B), ws);
}

// ---------------------------------------------------------------------------
// 4. PBMSI: preprocessing-based bit-mask substring index
// ---------------------------------------------------------------------------

class PBMSI {
public:
    // Single-sequence constructor. Queries compare substrings of this sequence
    // against substrings of the same sequence.
    explicit PBMSI(const string& sequence)
        : hasSecond_(false), threads_(resolveThreadCount(0)) {
        idx1_ = buildIndex(sequence);
    }

    // Two-sequence constructor for original vs mutated genome queries.
    PBMSI(const string& seq1, const string& seq2, int threads = 0)
        : hasSecond_(true), threads_(resolveThreadCount(threads)) {
        idx1_ = buildIndex(seq1);
        idx2_ = buildIndex(seq2);
    }

    // LCS query on sequence1[l1:r1] vs sequence2[l2:r2].
    // Ranges are half-open and clamped to valid bounds.
    int query(int l1, int r1, int l2, int r2) const;

    // Estimated memory footprint in MB.
    double memoryMB() const;

    size_t length1() const { return idx1_.len; }
    size_t length2() const { return hasSecond_ ? idx2_.len : idx1_.len; }

private:
    struct BlockInfo {
        uint32_t start;
        uint32_t end;
    };

    struct SeqIndex {
        string seq;                                  // original sequence
        size_t len = 0;
        size_t words = 0;
        uint64_t lastMask = 0;

        // Character masks partitioned into 64-bit blocks.
        array<vector<uint64_t>, 4> masks;

        // Valid bits in each 64-bit block.
        vector<uint64_t> blockValidMasks;

        // Directory: start coordinate of each 64-bit block.
        vector<BlockInfo> directory;
    };

    SeqIndex idx1_;
    SeqIndex idx2_;
    bool hasSecond_;
    int threads_;

    // Build global 64-bit block masks and block directory for one sequence.
    static SeqIndex buildIndex(const string& s) {
        SeqIndex ix;
        ix.seq = s;
        ix.len = s.size();
        ix.words = (ix.len + 63) / 64;

        if (ix.len == 0) {
            ix.lastMask = 0;
        } else {
            ix.lastMask =
                (ix.len & 63)
                    ? ((1ULL << (ix.len & 63)) - 1ULL)
                    : ~0ULL;
        }

        for (int c = 0; c < 4; ++c) {
            ix.masks[c].assign(ix.words, 0ULL);
        }

        for (size_t i = 0; i < ix.len; ++i) {
            const int ci = nucIndex(s[i]);
            if (ci >= 0) {
                ix.masks[ci][i >> 6] |= (1ULL << (i & 63));
            }
        }

        ix.directory.resize(ix.words);
        ix.blockValidMasks.resize(ix.words);

        for (size_t b = 0; b < ix.words; ++b) {
            const size_t start = b * 64;
            const size_t end = min(ix.len, start + 64);
            const size_t bits = end - start;

            ix.directory[b] = BlockInfo{
                static_cast<uint32_t>(start),
                static_cast<uint32_t>(end)
            };

            if (bits == 64) {
                ix.blockValidMasks[b] = ~0ULL;
            } else if (bits == 0) {
                ix.blockValidMasks[b] = 0ULL;
            } else {
                ix.blockValidMasks[b] = (1ULL << bits) - 1ULL;
            }
        }

        return ix;
    }

    // Clamp a signed input range to a valid half-open range.
    static pair<size_t, size_t> clampRange(int l, int r, size_t len) {
        size_t L = (l < 0) ? 0 : static_cast<size_t>(l);
        size_t R = (r < 0) ? 0 : static_cast<size_t>(r);

        if (L > len) L = len;
        if (R > len) R = len;
        if (L > R) R = L;

        return {L, R};
    }

    // Extract substring character masks from precomputed global masks.
    // This does not rescan the substring characters; it shifts bits out of
    // the preprocessed mask blocks.
    static void extractMasks(
        const SeqIndex& idx,
        size_t l,
        size_t r,
        array<vector<uint64_t>, 4>& out,
        int threads
    ) {
        const size_t len = (r > l) ? (r - l) : 0;
        const size_t outWords = (len + 63) / 64;

        for (int c = 0; c < 4; ++c) {
            vector<uint64_t>& v = out[c];
            if (v.size() != outWords) v.resize(outWords);
            fill(v.begin(), v.end(), 0ULL);
        }

        if (len == 0) return;

        const size_t baseWord = l >> 6;
        const unsigned offset = static_cast<unsigned>(l & 63);

        auto worker = [&](size_t wBegin, size_t wEnd) {
            for (size_t w = wBegin; w < wEnd; ++w) {
                const size_t srcWord = baseWord + w;

                for (int c = 0; c < 4; ++c) {
                    uint64_t val = 0;

                    if (srcWord < idx.words) {
                        val = idx.masks[c][srcWord] >> offset;

                        if (offset != 0 && srcWord + 1 < idx.words) {
                            val |= idx.masks[c][srcWord + 1] << (64 - offset);
                        }
                    }

                    out[c][w] = val;
                }
            }
        };

        // For very large substring masks, split extraction into tiles.
        // In this benchmark substring lengths are small, so this path is
        // mainly a scalability hook.
        if (threads > 1 && outWords >= 128) {
            const int actual = min(threads, static_cast<int>(outWords));
            if (actual > 1) {
                const size_t chunk = (outWords + actual - 1) / actual;
                vector<thread> workers;
                workers.reserve(actual);

                for (int t = 0; t < actual; ++t) {
                    const size_t b = static_cast<size_t>(t) * chunk;
                    if (b >= outWords) break;
                    const size_t e = min(b + chunk, outWords);
                    workers.emplace_back(worker, b, e);
                }

                for (auto& th : workers) th.join();
            } else {
                worker(0, outWords);
            }
        } else {
            worker(0, outWords);
        }

        const uint64_t lastMask =
            (len & 63)
                ? ((1ULL << (len & 63)) - 1ULL)
                : ~0ULL;

        for (int c = 0; c < 4; ++c) {
            out[c].back() &= lastMask;
        }
    }
};

int PBMSI::query(int l1, int r1, int l2, int r2) const {
    const SeqIndex& s2 = hasSecond_ ? idx2_ : idx1_;

    const pair<size_t, size_t> p1 = clampRange(l1, r1, idx1_.len);
    const pair<size_t, size_t> p2 = clampRange(l2, r2, s2.len);

    const size_t L1 = p1.first;
    const size_t R1 = p1.second;
    const size_t L2 = p2.first;
    const size_t R2 = p2.second;

    const size_t len1 = R1 - L1;
    const size_t len2 = R2 - L2;

    if (len1 == 0 || len2 == 0) return 0;

    array<vector<uint64_t>, 4> masks;
    vector<uint64_t> state;

    // Choose the shorter substring as bit-vector pattern.
    if (len1 <= len2) {
        extractMasks(idx1_, L1, R1, masks, threads_);
        string_view text(s2.seq.data() + L2, len2);
        return bitParallelWithMasks(masks, len1, text, state);
    } else {
        extractMasks(s2, L2, R2, masks, threads_);
        string_view text(idx1_.seq.data() + L1, len1);
        return bitParallelWithMasks(masks, len2, text, state);
    }
}

double PBMSI::memoryMB() const {
    auto indexBytes = [](const SeqIndex& ix) -> size_t {
        size_t b = 0;
        b += ix.seq.capacity();

        for (const auto& v : ix.masks) {
            b += v.capacity() * sizeof(uint64_t);
        }

        b += ix.blockValidMasks.capacity() * sizeof(uint64_t);
        b += ix.directory.capacity() * sizeof(BlockInfo);
        return b;
    };

    size_t total = indexBytes(idx1_);
    if (hasSecond_) total += indexBytes(idx2_);
    total += sizeof(*this);

    return static_cast<double>(total) / (1024.0 * 1024.0);
}

// ---------------------------------------------------------------------------
// DNA generation
// ---------------------------------------------------------------------------

// Generate uniformly random DNA.
string randomDNA(size_t length, mt19937& rng) {
    uniform_int_distribution<int> baseDist(0, 3);
    string s;
    s.resize(length);

    for (size_t i = 0; i < length; ++i) {
        s[i] = DNA_BASES[baseDist(rng)];
    }

    return s;
}

// Mutate DNA with substitution, insertion, and deletion events.
string mutateDNA(const string& parent, double mutationRate, mt19937& rng) {
    if (mutationRate <= 0.0) return parent;

    uniform_real_distribution<double> realDist(0.0, 1.0);
    uniform_int_distribution<int> opDist(0, 2);
    uniform_int_distribution<int> baseDist(0, 3);

    string out;
    out.reserve(parent.size());

    for (char c : parent) {
        if (realDist(rng) < mutationRate) {
            const int op = opDist(rng);

            if (op == 0) {
                // Substitution.
                int b = baseDist(rng);
                while (DNA_BASES[b] == c) b = baseDist(rng);
                out.push_back(DNA_BASES[b]);
            } else if (op == 1) {
                // Insertion before current character.
                out.push_back(DNA_BASES[baseDist(rng)]);
                out.push_back(c);
            } else {
                // Deletion: skip current character.
            }
        } else {
            out.push_back(c);
        }
    }

    if (out.empty()) {
        out.push_back(DNA_BASES[baseDist(rng)]);
    }

    return out;
}

// Generate random substring queries.
vector<Query> generateQueries(size_t n1, size_t n2, int count, mt19937& rng) {
    vector<Query> qs;
    qs.reserve(count);

    auto makeRange = [&](size_t n, int& l, int& r) {
        if (n == 0) {
            l = 0;
            r = 0;
            return;
        }

        const int maxLen = static_cast<int>(min<size_t>(1024, n));
        const int minLen = static_cast<int>(min<size_t>(64, n));

        uniform_int_distribution<int> lenDist(minLen, maxLen);
        const int len = lenDist(rng);

        uniform_int_distribution<int> startDist(0, static_cast<int>(n) - len);
        l = startDist(rng);
        r = l + len;
    };

    for (int i = 0; i < count; ++i) {
        int l1, r1, l2, r2;
        makeRange(n1, l1, r1);
        makeRange(n2, l2, r2);
        qs.push_back(Query{l1, r1, l2, r2});
    }

    return qs;
}

// ---------------------------------------------------------------------------
// Timing/statistics helpers
// ---------------------------------------------------------------------------

Stats computeStats(vector<double> values) {
    Stats st;
    if (values.empty()) return st;

    st.n = values.size();
    st.total = accumulate(values.begin(), values.end(), 0.0);
    st.avg = st.total / static_cast<double>(st.n);

    st.min = *min_element(values.begin(), values.end());
    st.max = *max_element(values.begin(), values.end());

    sort(values.begin(), values.end());

    if (st.n % 2 == 1) {
        st.median = values[st.n / 2];
    } else {
        st.median = 0.5 * (values[st.n / 2 - 1] + values[st.n / 2]);
    }

    double variance = 0.0;
    for (double v : values) {
        const double d = v - st.avg;
        variance += d * d;
    }
    variance /= static_cast<double>(st.n);
    st.stddev = sqrt(variance);

    return st;
}

// ---------------------------------------------------------------------------
// PBMSI parallel query runner
// ---------------------------------------------------------------------------

// Run many independent PBMSI bit-parallel substring queries in tiles.
// Each thread processes a contiguous tile of queries; synchronization occurs
// at thread join boundaries.
double benchmarkPBMSIParallel(
    const PBMSI& pbmsi,
    const vector<Query>& queries,
    int threads
) {
    using Clock = chrono::steady_clock;

    if (queries.empty()) return 0.0;

    const int hw = resolveThreadCount(0);
    if (threads < 1) threads = 1;
    if (threads > hw) threads = hw;

    int actualThreads = min<size_t>(static_cast<size_t>(threads), queries.size());
    if (actualThreads < 1) actualThreads = 1;

    // Sequential fast path.
    if (actualThreads == 1) {
        const auto start = Clock::now();
        uint64_t sum = 0;

        for (const Query& q : queries) {
            sum += static_cast<uint64_t>(pbmsi.query(q.l1, q.r1, q.l2, q.r2));
        }

        const auto end = Clock::now();

        volatile uint64_t preventOptimization = sum;
        (void)preventOptimization;

        return durationMs(end - start);
    }

    const size_t chunk = (queries.size() + actualThreads - 1) / actualThreads;

    vector<thread> workers;
    workers.reserve(actualThreads);

    atomic<uint64_t> checksum{0};

    const auto start = Clock::now();

    for (int t = 0; t < actualThreads; ++t) {
        const size_t b = static_cast<size_t>(t) * chunk;
        if (b >= queries.size()) break;

        const size_t e = min(b + chunk, queries.size());

        workers.emplace_back([&, b, e]() {
            uint64_t localSum = 0;

            for (size_t i = b; i < e; ++i) {
                const Query& q = queries[i];
                localSum += static_cast<uint64_t>(
                    pbmsi.query(q.l1, q.r1, q.l2, q.r2)
                );
            }

            checksum.fetch_add(localSum, memory_order_relaxed);
        });
    }

    for (auto& th : workers) th.join();

    const auto end = Clock::now();

    volatile uint64_t preventOptimization = checksum.load(memory_order_relaxed);
    (void)preventOptimization;

    return durationMs(end - start);
}

// ---------------------------------------------------------------------------
// Failure reporting
// ---------------------------------------------------------------------------

[[noreturn]]
void failMismatch(size_t datasetLength, size_t queryIndex, int expected, int actual) {
    cout << "FAILED\n"
         << "dataset " << datasetLength << "\n"
         << "query number " << queryIndex << "\n"
         << "expected " << expected << "\n"
         << "actual " << actual << "\n";
    cout.flush();
    std::exit(EXIT_FAILURE);
}

// ---------------------------------------------------------------------------
// Memory estimation helpers
// ---------------------------------------------------------------------------

double estimateDPMemoryMB(size_t len1, size_t len2) {
    const long double cells = static_cast<long double>(len1 + 1) *
                              static_cast<long double>(len2 + 1);
    const long double bytes = cells * sizeof(uint16_t);
    return static_cast<double>(bytes / (1024.0L * 1024.0L));
}

double estimateHSMemoryMB(size_t len1, size_t len2) {
    const size_t longer = max(len1, len2);
    const size_t shorter = min(len1, len2);

    long double bytes =
        static_cast<long double>(longer) * sizeof(int) +
        static_cast<long double>(shorter) * sizeof(int);

    // Rough container overhead.
    bytes += 4.0L * sizeof(vector<int>) + sizeof(vector<int>);

    return static_cast<double>(bytes / (1024.0L * 1024.0L));
}

double estimateBitMemoryMB(size_t len1, size_t len2) {
    const size_t patternLen = min(len1, len2);
    const size_t words = (patternLen + 63) / 64;

    // 4 character masks + state vector.
    const long double bytes = static_cast<long double>(words) * sizeof(uint64_t) * 5.0L;

    return static_cast<double>(bytes / (1024.0L * 1024.0L));
}

// ---------------------------------------------------------------------------
// CSV writers
// ---------------------------------------------------------------------------

void writeBenchmarkCSV(
    const string& filename,
    const vector<AlgorithmResult>& results
) {
    ofstream out(filename);
    out << "Algorithm,Length,Threads,Preprocessing_ms,Query_ms,Total_ms,"
           "Memory_MB,Correct,Queries,QueriesPerSecond\n";

    out << fixed << setprecision(6);

    for (const AlgorithmResult& r : results) {
        out << r.algorithm << ','
            << r.length << ','
            << r.threads << ','
            << r.preprocessing_ms << ','
            << r.query_ms << ','
            << r.total_ms << ','
            << r.memory_mb << ','
            << (r.correct ? "PASS" : "FAIL") << ','
            << r.queries << ','
            << r.queries_per_second << '\n';
    }
}

void writeScalingCSV(
    const string& filename,
    const vector<LengthTime>& rows
) {
    ofstream out(filename);
    out << "Length,DP,HS,Bit,PBMSI\n";
    out << fixed << setprecision(6);

    for (const LengthTime& r : rows) {
        out << r.length << ','
            << r.dpAvg << ','
            << r.hsAvg << ','
            << r.bitAvg << ','
            << r.pbAvg << '\n';
    }
}

void writeMemoryCSV(
    const string& filename,
    const vector<pair<string, double>>& rows
) {
    ofstream out(filename);
    out << "Algorithm,MemoryMB\n";
    out << fixed << setprecision(6);

    for (const auto& r : rows) {
        out << r.first << ',' << r.second << '\n';
    }
}

void writeSpeedupCSV(
    const string& filename,
    const vector<SpeedupRow>& rows
) {
    ofstream out(filename);
    out << "Threads,Runtime,Speedup,Efficiency\n";
    out << fixed << setprecision(6);

    for (const SpeedupRow& r : rows) {
        out << r.threads << ','
            << r.runtime_ms << ','
            << r.speedup << ','
            << r.efficiency << '\n';
    }
}

// ---------------------------------------------------------------------------
// Console printers
// ---------------------------------------------------------------------------

void printBenchmarkTable(const vector<LengthTime>& rows) {
    cout << "\nAverage query time per dataset length (ms/query)\n\n";

    cout << left << setw(10) << "Length"
         << right << setw(14) << "DP"
         << right << setw(14) << "HS"
         << right << setw(14) << "Bit"
         << right << setw(14) << "PBMSI"
         << "\n";

    cout << string(62, '-') << "\n";

    for (const LengthTime& r : rows) {
        cout << left << setw(10) << r.length
             << right << fixed << setprecision(4)
             << setw(14) << r.dpAvg
             << setw(14) << r.hsAvg
             << setw(14) << r.bitAvg
             << setw(14) << r.pbAvg
             << "\n";
    }
}

void printStatsSection(
    const vector<double>& dpTrials,
    const vector<double>& hsTrials,
    const vector<double>& bitTrials,
    const vector<double>& pbTrials
) {
    cout << "\nTiming statistics over all 10-query trials (ms)\n\n";

    cout << left << setw(14) << "Algorithm"
         << right << setw(14) << "Average"
         << right << setw(14) << "Median"
         << right << setw(14) << "Min"
         << right << setw(14) << "Max"
         << right << setw(14) << "StdDev"
         << "\n";

    cout << string(84, '-') << "\n";

    auto printRow = [](const string& name, const vector<double>& values) {
        Stats s = computeStats(values);
        cout << left << setw(14) << name
             << right << fixed << setprecision(4)
             << setw(14) << s.avg
             << setw(14) << s.median
             << setw(14) << s.min
             << setw(14) << s.max
             << setw(14) << s.stddev
             << "\n";
    };

    printRow("DP", dpTrials);
    printRow("HS", hsTrials);
    printRow("BitParallel", bitTrials);
    printRow("PBMSI", pbTrials);
}

void printSpeedupTable(const vector<SpeedupRow>& rows) {
    if (rows.empty()) return;

    cout << "\nPBMSI parallel scaling on largest dataset\n\n";

    cout << left << setw(10) << "Threads"
         << right << setw(16) << "Runtime(ms)"
         << right << setw(12) << "Speedup"
         << right << setw(14) << "Efficiency"
         << "\n";

    cout << string(52, '-') << "\n";

    for (const SpeedupRow& r : rows) {
        cout << left << setw(10) << r.threads
             << right << fixed << setprecision(4)
             << setw(16) << r.runtime_ms
             << setw(12) << r.speedup
             << setw(14) << r.efficiency
             << "\n";
    }
}

string bestOfFour(double dp, double hs, double bit, double pb) {
    array<pair<double, string>, 4> v;
    v[0] = {dp, "DP"};
    v[1] = {hs, "HS"};
    v[2] = {bit, "BitParallel"};
    v[3] = {pb, "PBMSI"};

    auto it = min_element(
        v.begin(),
        v.end(),
        [](const auto& a, const auto& b) {
            return a.first < b.first;
        }
    );

    return it->second;
}

string winnerForRange(
    const vector<LengthTime>& rows,
    size_t minLen,
    size_t maxLen
) {
    array<double, 4> totals = {0.0, 0.0, 0.0, 0.0};
    bool any = false;

    for (const LengthTime& r : rows) {
        if (r.length >= minLen && r.length <= maxLen) {
            any = true;
            totals[0] += r.dpAvg;
            totals[1] += r.hsAvg;
            totals[2] += r.bitAvg;
            totals[3] += r.pbAvg;
        }
    }

    if (!any) return "N/A";

    const string names[4] = {"DP", "HS", "BitParallel", "PBMSI"};

    int best = 0;
    for (int i = 1; i < 4; ++i) {
        if (totals[i] < totals[best]) best = i;
    }

    return names[best];
}

void printCategoryWinners(
    const vector<LengthTime>& rows,
    double totalDP,
    double totalHS,
    double totalBit,
    double totalPB,
    double memDP,
    double memHS,
    double memBit,
    double memPB
) {
    const string smallWinner = winnerForRange(rows, 0, 512);
    const string mediumWinner = winnerForRange(rows, 1024, 8192);
    const string largeWinner =
        winnerForRange(rows, 16384, numeric_limits<size_t>::max());

    const string fastestQuery = bestOfFour(totalDP, totalHS, totalBit, totalPB);
    const string leastMemory = bestOfFour(memDP, memHS, memBit, memPB);

    cout << "\nCategory Winners\n\n";
    cout << "Small strings  (<=512)     : " << smallWinner << "\n";
    cout << "Medium strings (1024-8192) : " << mediumWinner << "\n";
    cout << "Large strings  (>=16384)   : " << largeWinner << "\n";
    cout << "Fastest preprocessing      : DP/HS/BitParallel (no preprocessing)\n";
    cout << "Fastest query              : " << fastestQuery << "\n";
    cout << "Least memory               : " << leastMemory << "\n";
    cout << "Overall winner             : " << fastestQuery << "\n";
}

// ---------------------------------------------------------------------------
// Main benchmark driver
// ---------------------------------------------------------------------------

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    using Clock = chrono::steady_clock;

    const vector<size_t> lengths = {
        128, 256, 512, 1024, 2048,
        4096, 8192, 16384, 32768, 65536
    };

    const vector<double> mutationRates = {0.01, 0.02, 0.05, 0.10};

    constexpr int QUERIES_PER_DATASET = 1000;
    constexpr int TRIALS = 100;
    constexpr int QUERIES_PER_TRIAL = QUERIES_PER_DATASET / TRIALS;

    mt19937 rng(123456789u); // Fixed seed for reproducible results.

    const int maxThreads = resolveThreadCount(0);

    cout << "PBMSI benchmark started (available threads: " << maxThreads << ")\n";

    vector<AlgorithmResult> results;
    vector<LengthTime> lengthTimes;

    vector<double> allDpTrials;
    vector<double> allHsTrials;
    vector<double> allBitTrials;
    vector<double> allPbTrials;

    double totalDP = 0.0;
    double totalHS = 0.0;
    double totalBit = 0.0;
    double totalPB = 0.0;

    double largestMemDP = 0.0;
    double largestMemHS = 0.0;
    double largestMemBit = 0.0;
    double largestMemPB = 0.0;

    const size_t largestLength = lengths.empty() ? 0 : lengths.back();

    string scalingOriginal;
    string scalingMutated;
    vector<Query> scalingQueries;

    // Reused algorithm workspaces.
    DPWorkspace dpWork;
    HuntWorkspace hsWork;
    BitParallelWorkspace bitWork;

    auto queriesPerSecond = [](double queryMs, size_t queries) -> double {
        if (queryMs <= 1e-12) return 0.0;
        return static_cast<double>(queries) / (queryMs / 1000.0);
    };

    for (size_t li = 0; li < lengths.size(); ++li) {
        const size_t L = lengths[li];

        cout << "Length " << L << " ... " << flush;

        // Generate original and mutated genome.
        const string original = randomDNA(L, rng);

        // Cycle through mutation rates deterministically across lengths.
        const double rate = mutationRates[li % mutationRates.size()];
        const string mutated = mutateDNA(original, rate, rng);

        // Generate substring queries.
        const vector<Query> queries = generateQueries(
            original.size(),
            mutated.size(),
            QUERIES_PER_DATASET,
            rng
        );

        size_t maxLen1 = 0;
        size_t maxLen2 = 0;
        for (const Query& q : queries) {
            maxLen1 = max(maxLen1, static_cast<size_t>(q.r1 - q.l1));
            maxLen2 = max(maxLen2, static_cast<size_t>(q.r2 - q.l2));
        }

        // PBMSI preprocessing.
        const auto preStart = Clock::now();
        PBMSI pbmsi(original, mutated, maxThreads);
        const auto preEnd = Clock::now();

        const double preprocessingMs = durationMs(preEnd - preStart);

        vector<int> expected(QUERIES_PER_DATASET, 0);

        vector<double> dpTrials(TRIALS, 0.0);
        vector<double> hsTrials(TRIALS, 0.0);
        vector<double> bitTrials(TRIALS, 0.0);
        vector<double> pbSeqTrials(TRIALS, 0.0);

        // Run 100 trials of 10 queries each.
        for (int trial = 0; trial < TRIALS; ++trial) {
            const size_t b = static_cast<size_t>(trial) * QUERIES_PER_TRIAL;
            const size_t e = b + QUERIES_PER_TRIAL;

            // DP: correctness baseline.
            {
                const auto start = Clock::now();

                for (size_t qi = b; qi < e; ++qi) {
                    const Query& q = queries[qi];

                    string_view A(
                        original.data() + q.l1,
                        static_cast<size_t>(q.r1 - q.l1)
                    );
                    string_view B(
                        mutated.data() + q.l2,
                        static_cast<size_t>(q.r2 - q.l2)
                    );

                    expected[qi] = lcs_dp_view(A, B, dpWork);
                }

                dpTrials[trial] = durationMs(Clock::now() - start);
            }

            // Hunt-Szymanski.
            {
                const auto start = Clock::now();

                for (size_t qi = b; qi < e; ++qi) {
                    const Query& q = queries[qi];

                    string_view A(
                        original.data() + q.l1,
                        static_cast<size_t>(q.r1 - q.l1)
                    );
                    string_view B(
                        mutated.data() + q.l2,
                        static_cast<size_t>(q.r2 - q.l2)
                    );

                    const int actual = lcs_hunt_view(A, B, hsWork);
                    if (actual != expected[qi]) {
                        failMismatch(L, qi, expected[qi], actual);
                    }
                }

                hsTrials[trial] = durationMs(Clock::now() - start);
            }

            // Bit-parallel.
            {
                const auto start = Clock::now();

                for (size_t qi = b; qi < e; ++qi) {
                    const Query& q = queries[qi];

                    string_view A(
                        original.data() + q.l1,
                        static_cast<size_t>(q.r1 - q.l1)
                    );
                    string_view B(
                        mutated.data() + q.l2,
                        static_cast<size_t>(q.r2 - q.l2)
                    );

                    const int actual = lcs_bitparallel_view(A, B, bitWork);
                    if (actual != expected[qi]) {
                        failMismatch(L, qi, expected[qi], actual);
                    }
                }

                bitTrials[trial] = durationMs(Clock::now() - start);
            }

            // PBMSI sequential per-query verification/timing.
            {
                const auto start = Clock::now();

                for (size_t qi = b; qi < e; ++qi) {
                    const Query& q = queries[qi];
                    const int actual = pbmsi.query(q.l1, q.r1, q.l2, q.r2);

                    if (actual != expected[qi]) {
                        failMismatch(L, qi, expected[qi], actual);
                    }
                }

                pbSeqTrials[trial] = durationMs(Clock::now() - start);
            }
        }

        const double dpTotal = accumulate(dpTrials.begin(), dpTrials.end(), 0.0);
        const double hsTotal = accumulate(hsTrials.begin(), hsTrials.end(), 0.0);
        const double bitTotal = accumulate(bitTrials.begin(), bitTrials.end(), 0.0);
        const double pbSeqTotal = accumulate(pbSeqTrials.begin(), pbSeqTrials.end(), 0.0);

        allDpTrials.insert(allDpTrials.end(), dpTrials.begin(), dpTrials.end());
        allHsTrials.insert(allHsTrials.end(), hsTrials.begin(), hsTrials.end());
        allBitTrials.insert(allBitTrials.end(), bitTrials.begin(), bitTrials.end());
        allPbTrials.insert(allPbTrials.end(), pbSeqTrials.begin(), pbSeqTrials.end());

        // PBMSI parallel batch measurement.
        const double pbParallelTotal =
            benchmarkPBMSIParallel(pbmsi, queries, maxThreads);

        double pbBest = pbSeqTotal;
        int pbThreads = 1;

        if (pbParallelTotal > 1e-9 && pbParallelTotal < pbSeqTotal) {
            pbBest = pbParallelTotal;
            pbThreads = maxThreads;
        }

        // Memory estimates for this dataset.
        const double memDP = estimateDPMemoryMB(maxLen1, maxLen2);
        const double memHS = estimateHSMemoryMB(maxLen1, maxLen2);
        const double memBit = estimateBitMemoryMB(maxLen1, maxLen2);
        const double memPB = pbmsi.memoryMB();

        results.push_back(AlgorithmResult{
            "DP", L, 1, 0.0, dpTotal, dpTotal, memDP, true,
            static_cast<size_t>(QUERIES_PER_DATASET),
            queriesPerSecond(dpTotal, QUERIES_PER_DATASET)
        });

        results.push_back(AlgorithmResult{
            "HS", L, 1, 0.0, hsTotal, hsTotal, memHS, true,
            static_cast<size_t>(QUERIES_PER_DATASET),
            queriesPerSecond(hsTotal, QUERIES_PER_DATASET)
        });

        results.push_back(AlgorithmResult{
            "BitParallel", L, 1, 0.0, bitTotal, bitTotal, memBit, true,
            static_cast<size_t>(QUERIES_PER_DATASET),
            queriesPerSecond(bitTotal, QUERIES_PER_DATASET)
        });

        results.push_back(AlgorithmResult{
            "PBMSI", L, pbThreads, preprocessingMs, pbBest,
            preprocessingMs + pbBest, memPB, true,
            static_cast<size_t>(QUERIES_PER_DATASET),
            queriesPerSecond(pbBest, QUERIES_PER_DATASET)
        });

        lengthTimes.push_back(LengthTime{
            L,
            dpTotal / QUERIES_PER_DATASET,
            hsTotal / QUERIES_PER_DATASET,
            bitTotal / QUERIES_PER_DATASET,
            pbBest / QUERIES_PER_DATASET
        });

        totalDP += dpTotal;
        totalHS += hsTotal;
        totalBit += bitTotal;
        totalPB += pbBest;

        if (L == largestLength) {
            largestMemDP = memDP;
            largestMemHS = memHS;
            largestMemBit = memBit;
            largestMemPB = memPB;

            scalingOriginal = original;
            scalingMutated = mutated;
            scalingQueries = queries;
        }

        cout << "done\n";
    }

    // -----------------------------------------------------------------------
    // CSV output
    // -----------------------------------------------------------------------

    writeBenchmarkCSV("benchmark.csv", results);
    writeScalingCSV("scaling.csv", lengthTimes);

    writeMemoryCSV("memory.csv", {
        {"DP", largestMemDP},
        {"HS", largestMemHS},
        {"BitParallel", largestMemBit},
        {"PBMSI", largestMemPB}
    });

    // -----------------------------------------------------------------------
    // PBMSI thread scaling benchmark on largest dataset
    // -----------------------------------------------------------------------

    vector<SpeedupRow> speedupRows;

    if (!scalingQueries.empty()) {
        auto scalingPbmsi = make_unique<PBMSI>(
            scalingOriginal,
            scalingMutated,
            maxThreads
        );

        vector<int> threadCounts;
        for (int t : {1, 2, 4, 8, maxThreads}) {
            if (t >= 1 && t <= maxThreads) {
                if (find(threadCounts.begin(), threadCounts.end(), t) == threadCounts.end()) {
                    threadCounts.push_back(t);
                }
            }
        }

        double baseRuntime = 0.0;

        for (size_t i = 0; i < threadCounts.size(); ++i) {
            const int t = threadCounts[i];

            double rt = benchmarkPBMSIParallel(*scalingPbmsi, scalingQueries, t);
            if (rt < 1e-9) rt = 1e-9;

            if (t == 1) baseRuntime = rt;
            if (baseRuntime < 1e-9) baseRuntime = rt;

            const double speedup = baseRuntime / rt;
            const double efficiency = speedup / static_cast<double>(max(1, t));

            speedupRows.push_back(SpeedupRow{t, rt, speedup, efficiency});
        }
    }

    writeSpeedupCSV("speedup.csv", speedupRows);

    // -----------------------------------------------------------------------
    // Console reports
    // -----------------------------------------------------------------------

    printBenchmarkTable(lengthTimes);
    printStatsSection(allDpTrials, allHsTrials, allBitTrials, allPbTrials);
    printSpeedupTable(speedupRows);

    printCategoryWinners(
        lengthTimes,
        totalDP,
        totalHS,
        totalBit,
        totalPB,
        largestMemDP,
        largestMemHS,
        largestMemBit,
        largestMemPB
    );

    // -----------------------------------------------------------------------
    // Final summary
    // -----------------------------------------------------------------------

    double sumSpeedupDP = 0.0;
    int countSpeedupDP = 0;

    double sumSpeedupBit = 0.0;
    int countSpeedupBit = 0;

    for (const LengthTime& lt : lengthTimes) {
        if (lt.pbAvg > 1e-12) {
            if (lt.dpAvg > 1e-12) {
                sumSpeedupDP += lt.dpAvg / lt.pbAvg;
                ++countSpeedupDP;
            }

            if (lt.bitAvg > 1e-12) {
                sumSpeedupBit += lt.bitAvg / lt.pbAvg;
                ++countSpeedupBit;
            }
        }
    }

    const double avgSpeedupDP =
        (countSpeedupDP > 0) ? (sumSpeedupDP / countSpeedupDP) : 1.0;

    const double avgSpeedupBit =
        (countSpeedupBit > 0) ? (sumSpeedupBit / countSpeedupBit) : 1.0;

    double memoryIncrease = 0.0;
    if (largestMemBit > 1e-12) {
        memoryIncrease = (largestMemPB - largestMemBit) / largestMemBit * 100.0;
        if (memoryIncrease < 0.0) memoryIncrease = 0.0;
    }

    const string fastestAlgorithm = bestOfFour(totalDP, totalHS, totalBit, totalPB);

    cout << "\n"
         << "====================\n"
         << "RESULT SUMMARY\n"
         << "====================\n"
         << "Fastest Algorithm\n"
         << fastestAlgorithm << "\n"
         << "Average Speedup over DP\n"
         << fixed << setprecision(2) << avgSpeedupDP << "x\n"
         << "Average Speedup over BitParallel\n"
         << fixed << setprecision(2) << avgSpeedupBit << "x\n"
         << "Memory Increase\n"
         << fixed << setprecision(1) << memoryIncrease << "%\n"
         << "Correctness\n"
         << "PASS\n"
         << "====================\n";

    return 0;
}
