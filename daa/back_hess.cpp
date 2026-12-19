#include <iostream>
#include <vector>
#include <iomanip>
using namespace std;

int demand[] = {45, 65, 55, 75, 35, 50};
int pbSet[]  = {10, 20, 30, 40, 50, 60};
const int T = 6;
double bestCost = 1e18;
vector<int> bestSeq;
int visited = 0, pruned = 0, leaves = 0;

double stageCost(int pb, int d) {
    int psc = d - pb;
    return 0.025 * pb * pb + 0.015 * psc * psc;
}

void explore(int t, double soc, double acc, vector<int>& seq) {
    visited++;
    if (t > T) {
        leaves++;
        if (acc < bestCost) { bestCost = acc; bestSeq = seq; }
        return;
    }
    int d = demand[t - 1];
    for (int pb : pbSet) {
        if (pb > d) continue;
        double nsoc = soc - pb / 100.0;
        if (nsoc > 0.65 + 1e-9) continue;
        if (t <= T - 1 && nsoc < 0.15 - 1e-9) { pruned++; continue; }
        if (t == T && nsoc < 0) { pruned++; continue; }
        seq.push_back(pb);
        explore(t + 1, nsoc, acc + stageCost(pb, d), seq);
        seq.pop_back();
    }
}

int main() {
    vector<int> seq;
    explore(1, 0.65, 0.0, seq);
    cout << "Nodes visited: " << visited << "\n";
    cout << "Branches pruned (SOC violation): " << pruned << "\n";
    cout << "Feasible complete leaves: " << leaves << "\n";
    cout << "Minimum cost: " << fixed << setprecision(3) << bestCost << "\n";
    cout << "PB sequence: ";
    for (int v : bestSeq) cout << v << " ";
    cout << "\n";
    return 0;
}
