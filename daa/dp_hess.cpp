#include <iostream>
#include <vector>
#include <iomanip>
#include <cmath>
using namespace std;

int demand[] = {45, 65, 55, 75, 35, 50};
int pbSet[]  = {10, 20, 30, 40, 50, 60};
const int T = 6;
const int NS = 11;              // SOC states 0.15 .. 0.65 step 0.05
const double SOC_MIN = 0.15, SOC_MAX = 0.65, STEP = 0.05;
const double INF = 1e18;

double stageCost(int pb, int d) {
    int psc = d - pb;
    return 0.025 * pb * pb + 0.015 * psc * psc;
}

int idxOf(double soc) { return (int)round((soc - SOC_MIN) / STEP); }
double socOf(int i) { return SOC_MIN + i * STEP; }

int main() {
    vector<vector<double>> dp(T + 2, vector<double>(NS, INF));
    vector<vector<int>> ch(T + 2, vector<int>(NS, -1));
    for (int s = 0; s < NS; s++) dp[T + 1][s] = 0;

    for (int t = T; t >= 1; t--) {
        int d = demand[t - 1];
        for (int s = 0; s < NS; s++) {
            double soc = socOf(s);
            for (int pb : pbSet) {
                if (pb > d) continue;
                double nsoc = soc - pb / 100.0;
                if (nsoc > SOC_MAX + 1e-9) continue;
                if (t <= T - 1 && nsoc < SOC_MIN - 1e-9) continue;
                if (t == T && nsoc < 0) continue;
                double future = 0;
                if (t < T) {
                    int ni = idxOf(nsoc);
                    if (ni < 0 || ni >= NS) continue;
                    if (dp[t + 1][ni] >= 1e17) continue;
                    future = dp[t + 1][ni];
                }
                double total = stageCost(pb, d) + future;
                if (total < dp[t][s]) { dp[t][s] = total; ch[t][s] = pb; }
            }
        }
    }

    int startIdx = idxOf(0.65);
    cout << "Minimum total energy-loss cost: " << fixed << setprecision(3)
         << dp[1][startIdx] << "\n\n";

    cout << "t | Demand | PB* | PSC* | SOC_start | Stage Cost\n";
    int s = startIdx; double soc = 0.65;
    for (int t = 1; t <= T; t++) {
        int pb = ch[t][s];
        int d = demand[t - 1];
        int psc = d - pb;
        double c = stageCost(pb, d);
        cout << t << " |   " << d << "   | " << pb << "  |  " << psc
             << "  |   " << setprecision(2) << soc << "    |  "
             << setprecision(3) << c << "\n";
        soc -= pb / 100.0;
        s = idxOf(soc);
    }
    return 0;
}
