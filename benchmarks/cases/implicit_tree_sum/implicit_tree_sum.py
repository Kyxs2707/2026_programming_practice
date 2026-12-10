# 隐式完全二叉树递归求和：用下标表示节点，不建树。
import sys

sys.stdout.reconfigure(newline="\n")


def walk(i, n):
    if i >= n:
        return 0
    return i + walk(2 * i + 1, n) + walk(2 * i + 2, n)


n = int(input())
if n < 0:
    raise ValueError("n must be non-negative")
print(walk(0, n))
