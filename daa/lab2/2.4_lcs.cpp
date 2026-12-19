#include <iostream>
#include <algorithm>
#include <string>
using namespace std;

int lcs_len(string a, string b, int c[][101]) {
    int m = a.size(), n = b.size();
    for (int i = 0; i <= m; i++) {
        for (int j = 0; j <= n; j++) {
            if (i == 0 || j == 0) c[i][j] = 0;
            else if (a[i-1] == b[j-1]) c[i][j] = c[i-1][j-1] + 1;
            else c[i][j] = max(c[i-1][j], c[i][j-1]);
        }
    }
    return c[m][n];
}

void lcs_print(string a, string b, int c[][101]) {
    int i = a.size(), j = b.size();
    string res = "";
    while (i > 0 && j > 0) {
        if (a[i-1] == b[j-1]) {
            res.push_back(a[i-1]);
            i--; j--;
        } else if (c[i-1][j] == c[i][j]) {
            i--;
        } else if (c[i][j-1] == c[i][j]) {
            j--;
        } else {
            i--; j--;
        }
    }
    reverse(res.begin(), res.end());
    cout << "lcs = " << res << "\n";
}

int main() {
    string a, b;
    cout << "enter two strs: ";
    cin >> a >> b;
    int c[101][101]; // dp table, adjust size if needed
    int len = lcs_len(a, b, c);
    cout << "lcs len = " << len << "\n";
    lcs_print(a, b, c);
}
