# Design

## 文件

一个数据库对应 `data/<db>/`。一张表主要有：

```text
<table>.meta
<table>.dat
<table>.__<index>.idx
```

`.meta` 保存列、主键、外键和索引描述，`.dat` 保存记录，`.idx` 保存 B+ 树。

## 记录

数据页 32KB。页头和 slot 从前向后增长，记录内容从后向前增长。slot 保存记录的 offset、length 和状态。删除只释放 slot，后续插入空间不足时压紧页面。

RID：

```text
(page_id, slot_id)
```

记录本身保存 NULL 标记和实际值。VARCHAR 只保存实际长度。

## 索引

索引页 4KB。内部节点保存 key 和 child，叶节点保存 key 和 RID，并用 next 指针串起来。

索引支持：

```text
findEqual
findRange
insert
bulkBuild
```

批量导入先顺序写表，再按 key 排序，通过 `bulkBuild` 一次生成叶层和上层。

DELETE / UPDATE 采用 lazy stale entry：表记录是最终真值，索引命中后重新读取 RID 并确认记录仍存在且 key 仍匹配。这样普通删除不需要写 B+ 树合并代码。

## 查询

流程：

```text
SQL
 -> Parser
 -> bind/check
 -> candidate index selection
 -> enumerate rows / joins
 -> filter
 -> projection / aggregate
 -> order
 -> limit
```

条件只要涉及的表都已经绑定，就立即过滤。连接时如果当前表某个索引列能由前面表的值确定，就做索引查找。

多个索引都可用时，不维护额外统计文件，而是对 B+ 树做轻量 probe，比较候选 RID 数量，选择更小的一组。这对课程规模足够简单，也能避免固定选择第一个索引。

## 模块

```text
common.*   值、schema、RID、元信息序列化
storage.*  slotted page 和记录文件
bptree.*   B+ 树
parser.*   SQL tokenizer 和 parser
engine.*   schema、约束、查询、索引选择和执行
main.cpp   CLI 和 batch 输出
```
