#include <iostream>
#include <cmath>
using namespace std;

long long digs(long long n) {
    return (n == 0) ? 1 : (long long)log10(n) + 1;
}

long long ipow10(int m) {
    long long p = 1;
    for (int i = 0; i < m; i++) p *= 10;
    return p;
}

long long kara(long long x, long long y) {
    if (x < 10 || y < 10) return x * y;
    long long n = max(digs(x), digs(y));
    long long m = n / 2;
    long long p = ipow10(m);
    long long a1 = x / p, a0 = x % p;
    long long b1 = y / p, b0 = y % p;
    long long c0 = kara(a0, b0);
    long long c2 = kara(a1, b1);
    long long c1 = kara(a0 + a1, b0 + b1) - c0 - c2;
    return c2 * ipow10(2 * m) + c1 * p + c0;
}

int main() {
    long long x, y;
    cout << "enter first num: ";
    cin >> x;
    cout << "enter second num: ";
    cin >> y;
    cout << "prod = " << kara(x, y);
    return 0;
}
