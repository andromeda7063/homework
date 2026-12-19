#include <iostream>
#include <cstring>
#include <climits>
using namespace std;

int dp[1 << 20][20];
int path[1 << 20][20];

int tsp(int mask, int city, int n, int cost[][20])
{
    if (mask == (1 << n) - 1)
        return cost[city][0];
    if (dp[mask][city] != -1)
        return dp[mask][city];

    int ans = INT_MAX;
    for (int i = 0; i < n; i++)
    {
        if ((mask & (1 << i)) == 0)
        {
            int temp = cost[city][i] + tsp(mask | (1 << i), i, n, cost);
            if (temp < ans)
            {
                ans = temp;
                path[mask][city] = i;
            }
        }
    }
    return dp[mask][city] = ans;
}

int main()
{
    int n;
    cout << "Enter number of cities: ";
    cin >> n;

    int cost[20][20];
    cout << "Enter cost matrix:\n";
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++)
            cin >> cost[i][j];

    memset(dp, -1, sizeof(dp));
    memset(path, -1, sizeof(path));

    int ans = tsp(1, 0, n, cost);
    cout << "Minimum Cost = " << ans << endl;

    cout << "Path = 1";
    int mask = 1;
    int city = 0;
    while (mask != (1 << n) - 1)
    {
        int next = path[mask][city];
        cout << " -> " << next + 1;
        mask |= (1 << next);
        city = next;
    }
    cout << " -> 1" << endl;

    return 0;
}
