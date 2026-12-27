"""SQL 排序用的离线打分进程。第一段是问题，之后每段对应一个非空值。"""
import sys
from itertools import islice

from vector import Encoder


def texts():
    stream = sys.stdin.buffer
    for size in stream:
        yield stream.read(int(size)).decode('utf-8')


if __name__ == '__main__':
    encoder = Encoder()
    data = texts()
    query = encoder.encode(['为这个句子生成表示以用于检索相关文章：' + next(data)])[0]
    while True:
        batch = list(islice(data, 16))
        if not batch:
            break
        for score in encoder.encode(batch) @ query:
            print(float(score))
