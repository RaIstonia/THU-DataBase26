"""从 mydb 读取文本块，用本地 BGE 计算余弦相似度。"""
import argparse
import json
import subprocess
import tempfile
from pathlib import Path

import numpy as np
import onnxruntime as ort
from tokenizers import Tokenizer

here = Path(__file__).resolve().parent
root = here.parent.parent
model = root / '.semantic-local/model'
cases = [('范围索引怎么查连续的键？', 2), ('如何解析用户输入的 SQL？', 6),
         ('删除父记录会影响子表吗？', 4), ('怎样让多张表的连接更快？', 3)]


def read_rows(db, directory, document):
    sql = 'USE lab;\n'
    if directory is None:
        sql = (here / 'notes.sql').read_text(encoding='utf8')
    if document:
        # 空行分段，段内换行合并为一个空格。只写临时库。
        text = Path(document).read_text(encoding='utf8')
        sql = '\n'.join(sql.splitlines()[:3]) + '\n'
        blocks = [' '.join(t.split()) for t in text.split('\n\n') if t.strip()]
        for i, block in enumerate(blocks, 1):
            if "'" in block or '\\' in block or block == 'NULL':
                raise ValueError('示例导入不支持单引号、反斜杠或单独的 NULL')
            sql += f"INSERT INTO notes VALUES ({i},'{block}');\n"
    sql += '\nSELECT id, body FROM notes;\n'
    with tempfile.TemporaryDirectory() as temp:
        output = subprocess.run([db, '-b', '--data_dir', directory or temp],
                                input=sql, text=True, capture_output=True, check=True).stdout
    if '!ERROR' in output:
        raise ValueError(output)
    lines = output.strip().splitlines()
    start = lines.index('id,body') + 1
    rows = []
    for line in lines[start:]:
        if line == '@':
            break
        number, text = line.split(',', 1)
        rows.append((int(number), text))
    if not rows:
        raise ValueError('notes 里没有文本')
    return rows


class Encoder:
    def __init__(self):
        self.tokenizer = Tokenizer.from_file(str(model / 'tokenizer.json'))
        self.tokenizer.enable_padding()
        self.session = ort.InferenceSession(str(model / 'model_quantized.onnx'),
                                            providers=['CPUExecutionProvider'])

    def encode(self, texts):
        tokens = self.tokenizer.encode_batch(texts)
        if len(tokens[0].ids) > 512:
            raise ValueError('请把长文分段，每行含特殊符号至多 512 个 token')
        inputs = {'input_ids': [t.ids for t in tokens],
                  'attention_mask': [t.attention_mask for t in tokens],
                  'token_type_ids': [t.type_ids for t in tokens]}
        for key in inputs:
            inputs[key] = np.asarray(inputs[key], dtype=np.int64)
        hidden = self.session.run(None, inputs)[0]
        vectors = hidden[:, 0, :]
        return vectors / np.linalg.norm(vectors, axis=1, keepdims=True)


def search(encoder, rows, vectors, question, k, minimum):
    query = encoder.encode(['为这个句子生成表示以用于检索相关文章：' + question])[0]
    scores = vectors @ query
    result = []
    for i in np.argsort(-scores, kind='stable'):
        if scores[i] >= minimum:
            number, text = rows[i]
            result.append([number, float(scores[i]), text])
    return result[:k]


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('question', nargs='?')
    parser.add_argument('--db', default=str(root / 'mydb'))
    source = parser.add_mutually_exclusive_group()
    source.add_argument('--text', help='UTF-8 文本，空行分块')
    source.add_argument('--data', help='已有数据目录，读取 lab.notes(id,body)')
    parser.add_argument('-k', type=int)
    parser.add_argument('--min', type=float, default=-1)
    parser.add_argument('--test', action='store_true')
    args = parser.parse_args()
    if args.k is not None and args.k < 1 or not -1 <= args.min <= 1:
        parser.error('k 必须大于 0，阈值范围为 [-1,1]')
    if args.test and (args.text or args.data or args.k or args.min != -1):
        parser.error('测试使用默认样例和完整排名')
    if not args.test and not args.question:
        parser.error('请输入问题或 --test')
    rows = read_rows(args.db, args.data, args.text)
    encoder = Encoder()
    vectors = np.vstack([encoder.encode([text for _, text in rows[i:i+8]])
                         for i in range(0, len(rows), 8)])
    if args.test:
        results = {}
        for question, expected in cases:
            ranking = search(encoder, rows, vectors, question, None, -1)
            if ranking[0][0] != expected:
                raise RuntimeError((question, expected, ranking))
            results[question] = ranking
        print(json.dumps(results, ensure_ascii=False))
    else:
        hits = search(encoder, rows, vectors, args.question, args.k, args.min)
        for number, score, text in hits:
            print(f'{number}  {score:.4f}  {text}')
        if not hits:
            print('没有达到阈值的记录')
