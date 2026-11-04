# tinydb_2026

一个单用户关系数据库课程项目实现。代码只依赖 C++17 标准库，按课程 2026 文档的接口和 SQL 需求独立实现。

## 构建

```bash
./build.sh
# 或
make
```

生成 `./mydb`。

CI 环境对应 Debian 12 / GCC 12 / CMake 3.25，不需要额外依赖。

## 运行

交互模式：

```bash
./mydb
```

批处理模式：

```bash
./mydb -b < input.sql
```

初始化：

```bash
./mydb -b --init
```

指定数据库：

```bash
./mydb -b -d school < input.sql
```

批量导入：

```bash
./mydb -b -f data.csv -t student -d school
```

也支持：

```sql
LOAD DATA INFILE "data.csv" INTO TABLE student FIELDS TERMINATED BY ',';
```

默认数据目录是 `./data`，也可以用 `--data_dir` 指定。

## 已实现

必做部分：

- CREATE / DROP / USE DATABASE，SHOW DATABASES
- CREATE / DROP TABLE，SHOW TABLES，DESC
- INSERT / DELETE / UPDATE / SELECT
- WHERE 中的整数、浮点数、字符串比较和 AND
- 两表连接以及任意数量的隐式等值连接
- 主键、联合主键
- 外键、联合外键
- 主外键 ADD / DROP
- B+ 树索引、联合索引、单表多索引
- SELECT / UPDATE / DELETE 使用索引
- 批量导入和持久化
- CI batch 输出格式和命令行参数

扩展部分：

- VARCHAR 变长记录
- NULL / IS NULL / IS NOT NULL
- DATE
- UNIQUE
- LIKE `%` / `_`
- COUNT / SUM / AVG / MIN / MAX
- GROUP BY
- ORDER BY
- LIMIT / OFFSET
- IN 列表
- IN 子查询和单值子查询
- ON DELETE CASCADE / ON UPDATE CASCADE
- 多表连接
- 条件尽早过滤
- 多个可用索引时探测候选规模并选择候选更少的索引
- EXPLAIN

## 实现特点

记录文件使用 32KB slotted page。每条记录用 `(page, slot)` 定位，VARCHAR 真正按实际长度存储。

索引是单独的 4KB 页式 B+ 树。批量导入时不逐条维护树，而是先写数据，再排序并自底向上一次构建索引。普通 UPDATE / DELETE 不做复杂的 B+ 树合并：旧索引项允许暂时保留，查询索引后会用 RID 回表验证，新的版本继续插入。这使删除和更新实现比较短，同时不影响查询正确性。

查询执行不会先把整库装进内存。WHERE 条件在相关表已经出现时就立即判断；连接内表若能用索引，就直接按外表当前值查索引。单表查询存在多个可用索引时，会实际探测各索引返回的 RID 数量，使用候选更少的一个。

Parser 是本项目手写的小型 tokenizer + recursive descent parser，没有额外 parser runtime。

## 测试

```bash
make test
```

包含基础 SQL、主外键、联合键、级联、NULL、DATE、UNIQUE、聚合、分组、子查询、多表连接、索引分裂、命令行批量导入与持久化检查。

本地另外做过 100 万行导入测试：带主键和一个二级整数索引时，峰值内存约 128MB；索引等值与范围查询保持低内存。机器速度不同，时间不作为固定指标。

## 当前边界

没有实现 GUI、ALTER ADD/DROP COLUMN、Hash/Vector/Learned Index、LLM 语义算子、显式 JOIN 语法和相关子查询。

本实现按当前课程文档的 CI 契约编写并做了本地测试，但最终仍应在课程提供的实际 CI 环境中跑一遍；隐藏/后续更新的测例无法在本地预先保证。
