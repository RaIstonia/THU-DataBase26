"""在项目根目录运行，使用临时库检查 SQL 排序和执行计划。"""
import subprocess
import tempfile
from pathlib import Path

sql = Path('tools/semantic/notes.sql').read_text()
sql += """
EXPLAIN SELECT * FROM notes WHERE id = 1;
EXPLAIN SELECT * FROM notes WHERE id > 2;
EXPLAIN SELECT * FROM notes;
INSERT INTO notes VALUES (7,NULL);
SELECT id FROM notes ORDER BY SEMANTIC_SIMILARITY(body,'范围索引怎么查连续的键？') DESC LIMIT 1;
SELECT id FROM notes ORDER BY SEMANTIC_SIMILARITY(body,'如何解析用户输入的 SQL？') DESC LIMIT 1;
SELECT id FROM notes ORDER BY SEMANTIC_SIMILARITY(body,'怎样让多张表的连接更快？') DESC LIMIT 1;
SELECT id FROM notes ORDER BY SEMANTIC_SIMILARITY(body,'删除父记录会影响子表吗？') DESC LIMIT 1;
SELECT id FROM notes WHERE id <> 4 ORDER BY SEMANTIC_SIMILARITY(body,'删除父记录会影响子表吗？') DESC LIMIT 1;
SELECT id FROM notes ORDER BY SEMANTIC_SIMILARITY(body,'删除父记录会影响子表吗？') DESC LIMIT 1 OFFSET 6;
SELECT id FROM notes WHERE id < 0 ORDER BY SEMANTIC_SIMILARITY(body,'查询') DESC;
SELECT id FROM notes ORDER BY SEMANTIC_SIMILARITY(id,'查询') DESC;
SELECT id FROM notes WHERE id = 4;
"""
with tempfile.TemporaryDirectory() as data:
    result = subprocess.run(['./mydb', '-b', '--data_dir', data], input=sql,
                            text=True, capture_output=True, check=True)
blocks = [s.strip() for s in result.stdout.split('@') if s.strip()]
assert blocks[-13:-10] == ['plan\nIndexSeek notes using PRIMARY',
                          'plan\nIndexRange notes using PRIMARY', 'plan\nScan notes'], blocks
assert blocks[-9:-3] == ['id\n2', 'id\n6', 'id\n3', 'id\n4', 'id\n1', 'id\n7'], blocks
assert blocks[-3] == 'id' and blocks[-1] == 'id\n4', blocks
assert 'VARCHAR' in result.stderr + result.stdout
print('SQL semantic search and EXPLAIN passed')
