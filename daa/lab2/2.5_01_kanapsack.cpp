#include <iostream>
#include <algorithm>
using namespace std;

int knap(int w[], int p[], int n, int cap, int k[][101]) {
    for (int i = 0; i <= n; i++) {
        for (int c = 0; c <= cap; c++) {
            if (i == 0 || c == 0) k[i][c] = 0;
            else if (w[i-1] > c) k[i][c] = k[i-1][c];
            else k[i][c] = max(k[i-1][c], k[i-1][c-w[i-1]] + p[i-1]);
        }
    }
    return k[n][cap];
}

void print_items(int w[], int p[], int n, int cap, int k[][101]) {
    int i = n, c = cap;
    cout << "items taken: ";
    while (i > 0 && c > 0) {
        if (k[i][c] == k[i-1][c]) i--;
        else {
            cout << i << " ";
            c -= w[i-1];
            i--;
        }
    }
    cout << "\n";
}

int main() {
    int n, cap;
    cout << "enter num items: ";
    cin >> n;
    cout << "enter cap: ";
    cin >> cap;
    int w[n], p[n];
    cout << "enter weights: ";
    for (int i = 0; i < n; i++) cin >> w[i];
    cout << "enter profits: ";
    for (int i = 0; i < n; i++) cin >> p[i];
    int k[101][101];
    int ans = knap(w, p, n, cap, k);
    cout << "max profit = " << ans << "\n";
    print_items(w, p, n, cap, k);
}
