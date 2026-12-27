#pragma once

#include "common/value.h"
#include "system/meta.h"
#include "system/table.h"

#include <map>
#include <string>
#include <vector>

// 系统管理：管数据库和表。
//
// 磁盘上的样子：  data/<数据库名>/<表名>.meta   表结构
//                                 <表名>.dat    数据
//                                 <表名>.<索引名>.idx
//
// USE 一个数据库时，把它所有表的 .meta 读进来、打开成 Table 对象，
// 之后查询过程中元数据都在内存里，只有改表结构（DDL）时才写回 .meta。
class Catalog {
public:
    Catalog(const std::string& dataDir);
    ~Catalog();

    void initAll();   // --init：清空所有数据

    // ---- 数据库 ----
    void createDatabase(const std::string& name);
    void dropDatabase(const std::string& name);
    void useDatabase(const std::string& name);
    std::string currentDatabase();
    QueryResult showDatabases();

    // ---- 表 ----
    void createTable(TableMeta meta, std::vector<IndexMeta> uniques);
    void dropTable(const std::string& name);
    Table* getTable(const std::string& name);    // 不存在就抛异常
    std::vector<Table*> allTables();
    QueryResult showTables();
    QueryResult showIndexes();
    QueryResult describe(const std::string& name);

    // ---- ALTER TABLE ----
    void addIndex(const std::string& table, std::string name, const std::vector<std::string>& cols);
    void dropIndex(const std::string& table, const std::string& name);
    void addPrimaryKey(const std::string& table, const std::string& name, const std::vector<std::string>& cols);
    void dropPrimaryKey(const std::string& table);
    void addForeignKey(const std::string& table, ForeignKey fk);
    void dropForeignKey(const std::string& table, const std::string& name);
    void addUnique(const std::string& table, std::string name, const std::vector<std::string>& cols);

private:
    std::string root;
    std::string db;
    std::map<std::string, Table*> tables;   // key 是小写表名

    std::string dbDir();
    std::string metaPath(const std::string& table);
    std::string findDatabase(const std::string& name);
    void openAllTables();
    void closeAllTables();
    void save(Table* t);

    std::string newName(const TableMeta& m, const std::string& prefix);
    void checkForeignKey(const TableMeta& child, const ForeignKey& fk, const TableMeta& parent);
    void checkNoDuplicate(Table* t, const std::vector<std::string>& cols, bool allowNull);
};
