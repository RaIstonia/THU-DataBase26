# MyDB 答辩练习

先双击 study/读懂 MyDB.html 阅读教材，学完再打开 study/答辩手册.html。教材由 python3 study/book.py 生成。先从 SELECT 路径找到 useIndex，再做问答，请队友按追问检查解释。进度存在各自浏览器里。页面内代码是打包时的工作区快照。

## 本地演练

在项目根目录执行（macOS 或 Linux，C++17，Python 3.9–3.12，实测 3.9）。

```sh
c++ -std=c++17 -O2 -Isrc src/main.cpp src/*/*.cpp -o mydb
./mydb -b --data_dir "$(mktemp -d)" < study/practice.sql
python3 study/space.py
```

## 语义检索

首次安装从 PyPI 获取依赖、从 ModelScope 下载 Xenova/bge-small-zh-v1.5 量化模型。依赖和权重存放在 .semantic-local，后续推理离线运行。

```sh
sh tools/semantic/setup.sh
.semantic-local/venv/bin/python tools/semantic/vector.py --test
.semantic-local/venv/bin/python tools/semantic/vector.py '删除父记录会影响子表吗？' -k 2 --min 0.6
.semantic-local/venv/bin/python tools/semantic/vector.py '哪里可以修单车？' --text tools/semantic/sample.txt -k 1
```

默认样例和 --text 都使用临时库。UTF-8 文本以空行分段，单段最多 2000 字节且含特殊标记不超过 512 token，示例导入不支持单引号、反斜杠或独立的 NULL。用 --data 指定已有目录时读取 lab.notes(id,body)，要求整数编号和单行非空值文本。

Python 每次重新编码并扫描全部向量，适合小样例。--test 检查四个问题第一名的段号。相似度仅用于排序，不能验证事实。SQL 演练见根目录 README 和第 09 步。运行 python3 tools/semantic/test_sql.py 可检查执行计划和语义排序。

改源码后先核对 cards.txt 和 page.in 中的行号。修改内置样例后用 --test 的 JSON 输出更新 study/ranks.json。运行 python3 study/build.py 刷新手册。页面包含源码，请只在组内共享。
