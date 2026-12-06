# 递归控制负载：线性链与二叉树、small 与 big 两组整数对照，每轮固定 9 次调用。
import sys

sys.stdout.reconfigure(newline="\n")

small = 1
big = 100000000000


def rec_small(k):
    if k <= 0:
        return 0
    return small + rec_small(k - 1)


def rec_large(k):
    if k <= 0:
        return 0
    return big + rec_large(k - 1)


def walk_small(i, n):
    if i >= n:
        return 0
    return small + i + walk_small(2 * i + 1, n) + walk_small(2 * i + 2, n)


def walk_large(i, n):
    if i >= n:
        return 0
    return big + i + walk_large(2 * i + 1, n) + walk_large(2 * i + 2, n)


def run(mode, n):
    s = 0
    i = 0
    if mode == "loop":
        while i < n:
            s += 1
            i += 1
    elif mode == "chain_small":
        while i < n:
            s += rec_small(8)
            i += 1
    elif mode == "chain_large":
        while i < n:
            s += rec_large(8)
            i += 1
    elif mode == "tree_small":
        while i < n:
            s += walk_small(0, 4)
            i += 1
    elif mode == "tree_large":
        while i < n:
            s += walk_large(0, 4)
            i += 1
    else:
        raise ValueError("unknown mode")
    return s


mode = input()
n = int(input())
if n < 0:
    raise ValueError("n must be non-negative")
print(run(mode, n))
