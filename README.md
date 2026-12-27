# mydb

数据库系统概论大作业：一个单用户的关系数据库，C++17 写的，只用标准库。

## 编译

```bash
make
```

会在当前目录生成 `./mydb`。没装 cmake 的话也可以直接：

```bash
g++ -std=c++17 -O2 -Isrc src/*/*.cpp src/main.cpp -o mydb
```

## 运行

```bash
./mydb                      # 交互模式，语句以分号结尾
./mydb -b < input.sql       # 批处理模式（评测用），一行一条语句
./mydb --init               # 清空所有数据
./mydb -b -d DB -t T -f data.csv   # 把 csv 导入数据库 DB 的表 T
```

数据默认放在 `./data`，可以用 `--data_dir` 改。

## 代码结构

从下往上分了几层，每层只调用它下面那一层：

```
src/
  main.cpp              命令行参数，批处理/交互模式的输入输出
  parser/               SQL 文本 -> Statement（手写的词法分析 + 递归下降）
  query/                执行语句
    executor.cpp          分发语句；INSERT / DELETE / UPDATE / LOAD；主键、外键、UNIQUE 检查；级联
    select.cpp            SELECT：绑定列名 -> 逐表枚举（能用索引就用）-> 过滤 -> 聚合/分组 -> 排序 -> 分页
  system/               系统管理
    catalog.cpp           数据库和表的管理，DESC/SHOW，ALTER TABLE
    table.cpp             一张表 = 数据文件 + 它的全部索引；增删改一行时同步所有索引
    meta.cpp              表结构，存成 .meta 文本文件
  record/record_file    槽页（slotted page），存变长记录
  index/bplus_tree      B+ 树：插入（分裂）、删除、等值查找、范围查找、批量建树
  fs/page_file          页式文件：按 8KB 一页读写，文件只打开一次
  common/value          值、行、RID 这些公共类型
```

几条约定：

1. 记录文件和索引文件通过 `PageFile` 按页读写，表定义单独保存在 .meta 文件中。
2. `Table` 负责在增删改记录时同步维护索引，批量导入后统一重建索引。
3. `USE` 数据库时把所有表的元数据读进内存，只有改表结构时才写回 `.meta`。

## 支持的功能

- 数据库、表的增删查（SHOW / DESC），SHOW INDEXES
- INSERT / DELETE / UPDATE / SELECT，WHERE 里的比较、AND、IS NULL、LIKE、IN 列表、子查询
- 多表连接，GROUP BY、聚合函数（COUNT / SUM / AVG / MIN / MAX），ORDER BY、LIMIT / OFFSET
- 主键、外键（都可以是联合的），UNIQUE，ON DELETE / UPDATE CASCADE
- B+ 树索引，ALTER TABLE 增删索引、主键、外键、UNIQUE
- 类型：INT、FLOAT、VARCHAR（变长存储）、DATE
- LOAD DATA 批量导入

## 本地语义检索（可选）

编译 mydb 后，在仓库根目录运行。首次安装需联网下载 Python 依赖和 BGE-small-zh-v1.5 量化模型，之后在本地 CPU 上推理。

```sh
sh tools/semantic/setup.sh
.semantic-local/venv/bin/python tools/semantic/vector.py --test
.semantic-local/venv/bin/python tools/semantic/vector.py '哪里可以修单车？' --text tools/semantic/sample.txt -k 1
.semantic-local/venv/bin/python tools/semantic/vector.py '删除父记录会影响子表吗？' --min 0.6
```

默认用临时库加载 notes.sql。--text 按空行拆分 UTF-8 文本，--data 可读取已有目录中的 lab.notes(id,body)。脚本从 mydb 读取记录，计算向量余弦相似度后筛选和排序。它独立于 C++ 引擎，不增加 SQL 语法，不参与 make。
