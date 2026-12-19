#include <iostream>
#include <climits>
using namespace std;

int mcm(int d[], int n) {
    int m[n-1][n-1];
    for (int i = 0; i < n-1; i++) m[i][i] = 0;
    for (int diff = 1; diff < n-1; diff++) {
        for (int i = 0; i < n-1-diff; i++) {
            int j = i + diff;
            m[i][j] = INT_MAX;
            for (int k = i; k < j; k++) {
                int c = m[i][k] + m[k+1][j] + d[i] * d[k+1] * d[j+1];
                if (c < m[i][j]) m[i][j] = c;
            }
        }
    }
    return m[0][n-2];
}

int main() {
    int n;
    cout << "enter n: ";
    cin >> n;
    int d[n];
    cout << "enter dim arr: ";
    for (int i = 0; i < n; i++) cin >> d[i];
    int r = mcm(d, n);
    cout << "min mult = " << r;
}
