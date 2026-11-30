import sys

sys.stdout.reconfigure(newline="\n")

n = int(sys.stdin.readline())
i = 0
total = 0
squares = 0
while i < n:
    total = total + i
    squares = squares + i * i
    i = i + 1
print(total)
print(squares)
