# 快速排序差分微基准：在函数内构造 a[i] = i，再执行一个固定循环体。
import sys

sys.stdout.reconfigure(newline="\n")


def inc(_):
    return 1


def rec(k):
    if k <= 0:
        return 0
    return 1 + rec(k - 1)


def run(mode, n):
    limit = n + 1 if mode == "compare" else n
    a = []
    i = 0
    while i < limit:
        a.append(i)
        i += 1

    s = 0
    if mode == "baseline":
        i = 0
        while i < n:
            s += 1
            i += 1
    elif mode == "read":
        i = 0
        while i < n:
            s += a[i]
            i += 1
    elif mode == "write":
        i = 0
        while i < n:
            a[i] = i
            i += 1
        if n > 0:
            s = a[n - 1]
    elif mode == "compare":
        i = 0
        while i < n:
            if a[i] <= a[i + 1]:
                s += 1
            i += 1
    elif mode == "swap":
        i = 0
        while i < n // 2:
            j = n - 1 - i
            t = a[i]
            a[i] = a[j]
            a[j] = t
            i += 1
        if n > 0:
            s = a[0]
    elif mode == "call":
        i = 0
        while i < n:
            s += inc(i)
            i += 1
    elif mode == "recur":
        i = 0
        while i < n:
            s += rec(8)
            i += 1
    else:
        raise ValueError("unknown mode")
    return s


mode = input()
n = int(input())
if n < 0:
    raise ValueError("n must be non-negative")
print(run(mode, n))
