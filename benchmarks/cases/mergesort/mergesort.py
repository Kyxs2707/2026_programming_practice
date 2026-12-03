# 迭代式自底向上归并排序，算法取自 A.py，仅统一换行输出。
import sys

sys.stdout.reconfigure(newline="\n")


# 迭代式归并排序，从小到大
def merge_sort(nums: list, n: int):
    width = 1  # 默认从长度1开始归并
    temp = [0] * n  # 申请O(n)的额外复杂度

    # 开始归并
    while width < n:
        # 通过计算方法获得左右区间，left为闭区间
        for left in range(0, n, width * 2):
            right = min(left + width * 2, n)  # 开区间，考虑边界问题
            mid = min(left + width, n)  # mid，属于右侧

            # 合并
            i, j, k = left, mid, 0  # 分别为左区间，右区间，临时数组的遍历指针
            while i < mid and j < right:
                # 小于等于写入临时数组
                if nums[i] <= nums[j]:
                    temp[k] = nums[i]
                    i += 1
                else:
                    temp[k] = nums[j]
                    j += 1
                k += 1
            # 合并剩余的左区间
            while i < mid:
                temp[k] = nums[i]
                k += 1
                i += 1
            # 合并剩余的右区间
            while j < right:
                temp[k] = nums[j]
                k += 1
                j += 1

            # 写回原数组
            o, t = left, 0  # 为原数组，临时数组的遍历指针
            while o < right:
                nums[o] = temp[t]
                o += 1
                t += 1
        # 完成一轮迭代，长度增加
        width *= 2


n = int(input())
nums = list(map(int, input().split()))
merge_sort(nums, n)
result = " ".join(map(str, nums))
print(result)
