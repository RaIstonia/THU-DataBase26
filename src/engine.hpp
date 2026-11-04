#pragma once
#include "bptree.hpp"
#include "parser.hpp"
#include "storage.hpp"
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace tinydb {

class Engine {
public:
    Engine(std::filesystem::path data_dir="./data", bool batch=false);
    void init();
    bool setDatabase(const std::string& db);
    QueryResult execute(const Statement& s);
    QueryResult bulkLoad(const std::string& file,const std::string& table,const std::string& db="");
    const std::string& currentDatabase() const { return db_; }
private:
    struct BoundRow { std::string table; RID rid; std::vector<Value> row; };
    struct FkHit {
        TableMeta table;
        ForeignKey fk;
        std::vector<RID> ids;
    };
    typedef std::vector<BoundRow> Ctx;
    std::filesystem::path root_;
    std::string db_;
    bool batch_;

    std::filesystem::path dbPath() const;
    std::filesystem::path metaPath(const std::string& t) const;
    std::filesystem::path dataPath(const std::string& t) const;
    std::filesystem::path indexPath(const std::string& t,const IndexMeta& x) const;
    bool loadTable(const std::string& t,TableMeta& m) const;
    bool saveTable(const TableMeta& m) const;
    std::vector<TableMeta> allTables() const;
    std::string autoName(const TableMeta& m,const std::string& prefix) const;

    QueryResult createTable(const CreateTableStmt& c);
    QueryResult alterTable(const AlterStmt& a);
    bool makeIndex(TableMeta& m,IndexMeta idx,std::string& err);
    bool rebuildIndex(const TableMeta& m,const IndexMeta& idx,std::string& err) const;
    bool dropIndexFile(const TableMeta& m,const IndexMeta& idx) const;
    bool addIndexEntries(const TableMeta& m,const std::vector<Value>& row,RID rid) const;

    bool coerce(const Column& c,Value& v,std::string& err) const;
    bool checkRow(const TableMeta& m,const std::vector<Value>& row,RID* self,std::string& err) const;
    bool indexHasLiveKey(const TableMeta& m,const IndexMeta& idx,const std::vector<int64_t>& key,RID* ignore) const;
    bool referenced(const TableMeta& target,const std::vector<Value>& row,std::vector<std::pair<TableMeta,ForeignKey>>& refs) const;

    QueryResult insertRows(const InsertStmt& s);
    QueryResult deleteRows(const DeleteStmt& s);
    QueryResult updateRows(const UpdateStmt& s);
    QueryResult runSelect(const SelectStmt& in);
    QueryResult explain(const SelectStmt& in);

    bool bindSelect(SelectStmt& q,std::vector<TableMeta>& metas,std::string& err) const;
    bool bindColumn(ColumnRef& c,const std::vector<TableMeta>& metas,std::string& err) const;
    const Value* resolve(const ColumnRef& c,const Ctx& ctx,const std::vector<TableMeta>& metas) const;
    bool condReady(const Condition& c,const Ctx& ctx) const;
    bool evalCond(const Condition& c,const Ctx& ctx,const std::vector<TableMeta>& metas,
                  const std::unordered_map<const SelectStmt*,std::vector<Value>>& subs) const;
    bool like(const std::string& s,const std::string& p) const;
    bool ctxHas(const Ctx& ctx, const std::string& name) const;
    bool lookupBound(const Ctx& ctx, const std::string& table, const std::string& col, Value& v) const;
    std::pair<bool,std::vector<RID>> candidates(const std::string& table,const TableMeta& m,const SelectStmt& q,const Ctx& ctx) const;
    void enumerate(const SelectStmt& q,const std::vector<TableMeta>& metas,size_t depth,Ctx& ctx,
                   const std::unordered_map<const SelectStmt*,std::vector<Value>>& subs,
                   std::vector<Ctx>& hits) const;
    void joinStep(const SelectStmt& q,const std::vector<TableMeta>& metas,size_t depth,Ctx& ctx,
                  const std::unordered_map<const SelectStmt*,std::vector<Value>>& subs,
                  std::vector<Ctx>& hits,std::unordered_set<uint64_t>& seen,
                  const TableMeta& m,RID rid,const std::vector<char>& raw) const;

    std::vector<RID> matchingRows(const TableMeta& m,const std::vector<Condition>& where,std::string& err);
    bool incomingRows(const TableMeta& target,const std::vector<Value>& row,std::vector<FkHit>& hits) const;
    bool deleteOne(const TableMeta& m,RID rid,const std::vector<Value>& row,std::string& err);
};

}
