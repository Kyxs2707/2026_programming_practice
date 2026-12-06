# 快速排序，算法取自作业 B.py：三路划分、随机基准、短边递归长边循环。
# 与 B.py 的差别只有两处：用固定种子的线性同余序列代替 random.randint，
# 保证两语言选取相同基准且每次运行可复现；统一 LF 输出。
import sys

sys.stdout.reconfigure(newline="\n")

rng_state = 20261205


def next_rand(low, high):
    global rng_state
    rng_state = (rng_state * 1103515245 + 12345) % 2147483648
    return low + rng_state % (high - low + 1)


def read_nums(line):
    return [int(part) for part in line.split()]


def quick_sort(nums, left, right):
    xleft, xright = left, right
    while True:
        if xleft >= xright:
            break
        key_idx = next_rand(xleft, xright)
        nums[xleft], nums[key_idx] = nums[key_idx], nums[xleft]
        key = nums[xleft]

        l, r, idx = xleft - 1, xright + 1, xleft
        while idx < r:
            if nums[idx] < key:
                l += 1
                nums[idx], nums[l] = nums[l], nums[idx]
                idx += 1
            elif nums[idx] > key:
                r -= 1
                nums[idx], nums[r] = nums[r], nums[idx]
            else:
                idx += 1

        left_width, right_width = l - xleft + 1, xright - r + 1
        if left_width < right_width:
            quick_sort(nums, xleft, l)
            xleft = r
        else:
            quick_sort(nums, r, xright)
            xright = l


n = int(input())
nums = read_nums(input())
quick_sort(nums, 0, n - 1)
print(" ".join(map(str, nums)))
