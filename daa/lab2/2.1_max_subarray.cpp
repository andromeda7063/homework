#include <iostream>
#include <algorithm>
using namespace std;

struct node {
    int sum, st, en;
};

node cross(int arr[], int l, int m, int r) {
    int s = 0, lsum = -1e9, li = m;
    for (int i = m; i >= l; i--) {
        s += arr[i];
        if (s > lsum) {
            lsum = s;
            li = i;
        }
    }
    s = 0;
    int rsum = -1e9, ri = m + 1;
    for (int i = m + 1; i <= r; i++) {
        s += arr[i];
        if (s > rsum) {
            rsum = s;
            ri = i;
        }
    }
    node ans;
    ans.sum = lsum + rsum;
    ans.st = li;
    ans.en = ri;
    return ans;
}

node maxsub(int arr[], int l, int r) {
    if (l == r) {
        node tmp;
        tmp.sum = arr[l];
        tmp.st = l;
        tmp.en = l;
        return tmp;
    }
    int m = (l + r) / 2;
    node left = maxsub(arr, l, m);
    node right = maxsub(arr, m + 1, r);
    node mid = cross(arr, l, m, r);
    if (left.sum >= right.sum && left.sum >= mid.sum) return left;
    else if (right.sum >= left.sum && right.sum >= mid.sum) return right;
    else return mid;
}

int main() {
    int n;
    cout << "enter size: ";
    cin >> n;
    int arr[n];
    cout << "enter elements:\n";
    for (int i = 0; i < n; i++) cin >> arr[i];
    node ans = maxsub(arr, 0, n - 1);
    cout << "\nmax subarr sum = " << ans.sum << endl;
    cout << "subarr: ";
    for (int i = ans.st; i <= ans.en; i++) cout << arr[i] << " ";
    return 0;
}
