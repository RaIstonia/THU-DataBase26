CREATE DATABASE lab;
USE lab;
CREATE TABLE notes (id INT NOT NULL, body VARCHAR(2000), PRIMARY KEY (id));
INSERT INTO notes VALUES (1,'记录变长后原位置放不下时，删除旧记录再插入。新 RID 用于重建索引项。');
INSERT INTO notes VALUES (2,'索引范围查询：B+ 树的叶子用 next 相连。先定位下界，再向右扫描直到超过区间上限。');
INSERT INTO notes VALUES (3,'连接优化：多表连接中先过滤外表，再用当前行的键查内表索引，减少无效组合。');
INSERT INTO notes VALUES (4,'外键级联：父表删除后若设置了级联删除，引用该主键的子表记录也会被移除。');
INSERT INTO notes VALUES (5,'程序重启后切换数据库，目录管理器从元数据文件中恢复表结构和索引定义。');
INSERT INTO notes VALUES (6,'SQL 解析：词法分析将 SQL 字符串切分成标识符、数字和符号，再由解析器构造语句。');
