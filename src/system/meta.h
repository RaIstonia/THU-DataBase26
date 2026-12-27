#pragma once

#include "common/value.h"

#include <string>
#include <vector>

// 表的元数据（表结构），每张表存成一个 .meta 文本文件

struct Column {
    std::string name;
    DataType type = TYPE_INT;
    int size = 0;           // VARCHAR(n) 里的 n
    bool notNull = false;
    bool hasDefault = false;
    Value defaultValue;
};

struct ForeignKey {
    std::string name;
    std::vector<std::string> columns;      // 本表的列
    std::string refTable;
    std::vector<std::string> refColumns;   // 被引用表的主键列
    bool onDeleteCascade = false;
    bool onUpdateCascade = false;
};

enum IndexKind {
    INDEX_PRIMARY,   // 主键自动建的索引
    INDEX_FOREIGN,   // 外键自动建的索引（名字和外键一样）
    INDEX_UNIQUE,    // UNIQUE 约束
    INDEX_NORMAL     // 用户 ADD INDEX 建的
};

struct IndexMeta {
    std::string name;
    std::vector<std::string> columns;
    IndexKind kind = INDEX_NORMAL;
};

struct TableMeta {
    std::string name;
    std::vector<Column> columns;
    std::vector<std::string> primaryKey;
    std::string primaryName;
    std::vector<ForeignKey> foreignKeys;
    std::vector<IndexMeta> indexes;

    int findColumn(const std::string& col) const;    // 找不到返回 -1
    int findIndex(const std::string& name) const;    // 找不到返回 -1
};

void saveMeta(const std::string& path, const TableMeta& m);
TableMeta loadMeta(const std::string& path);

// 把一个值转成某一列的类型（比如 INT 常量放进 FLOAT 列）。
// 类型不对、字符串太长、日期不合法、NOT NULL 列给了 NULL，都会抛异常。
void castValue(const Column& col, Value& v);
