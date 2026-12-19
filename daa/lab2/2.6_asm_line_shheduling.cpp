#include <iostream>
using namespace std;

int main() {
    int n;
    cout << "Enter number of stations: ";
    cin >> n;

    int MAX = n;
    int a[2][MAX], t[2][MAX];
    int e[2], x[2];
    int f1[MAX], f2[MAX];

    cout << "Enter processing times for Line 1:\n";
    for (int i = 0; i < n; i++)
        cin >> a[0][i];

    cout << "Enter processing times for Line 2:\n";
    for (int i = 0; i < n; i++)
        cin >> a[1][i];

    cout << "Enter transfer times from Line 1 to Line 2:\n";
    for (int i = 0; i < n - 1; i++)
        cin >> t[0][i];

    cout << "Enter transfer times from Line 2 to Line 1:\n";
    for (int i = 0; i < n - 1; i++)
        cin >> t[1][i];

    cout << "Enter entry times for Line 1 and Line 2: ";
    cin >> e[0] >> e[1];

    cout << "Enter exit times for Line 1 and Line 2: ";
    cin >> x[0] >> x[1];

    f1[0] = e[0] + a[0][0];
    f2[0] = e[1] + a[1][0];

    for (int i = 1; i < n; i++) {
        f1[i] = min(f1[i - 1] + a[0][i],
                    f2[i - 1] + t[1][i - 1] + a[0][i]);
        f2[i] = min(f2[i - 1] + a[1][i],
                    f1[i - 1] + t[0][i - 1] + a[1][i]);
    }

    int ans = min(f1[n - 1] + x[0], f2[n - 1] + x[1]);
    cout << "Minimum time = " << ans << endl;

    return 0;
}
