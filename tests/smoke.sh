#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN="$ROOT/mydb"
DATA="$ROOT/.test-data"
rm -rf "$DATA"
"$BIN" -b --data_dir "$DATA" --init
cat > "$ROOT/.smoke.sql" <<'SQL'
CREATE DATABASE school;
USE school;
CREATE TABLE dept (id INT NOT NULL, name VARCHAR(24), PRIMARY KEY (id));
CREATE TABLE student (id INT NOT NULL, dept_id INT, name VARCHAR(24), age INT, score FLOAT, born DATE, PRIMARY KEY (id), FOREIGN KEY fk_dept(dept_id) REFERENCES dept(id));
ALTER TABLE student ADD INDEX idx_age(age);
ALTER TABLE student ADD INDEX idx_dept_age(dept_id, age);
INSERT INTO dept VALUES (1,'CS'),(2,'EE');
INSERT INTO student VALUES (1,1,'Alice',20,95.5,'2006-01-02'),(2,1,'Bob',19,88.0,'2007-02-03'),(3,2,'Carol',NULL,91.25,'2006-05-06');
SELECT name FROM student WHERE id = 2;
SELECT name FROM student WHERE age >= 19 AND age < 21 ORDER BY age DESC;
SELECT name FROM student WHERE name LIKE 'A%';
SELECT dept_id, COUNT(*), AVG(score) FROM student GROUP BY dept_id ORDER BY dept_id;
SELECT id,name FROM student ORDER BY id LIMIT 1 OFFSET 1;
SELECT student.name,dept.name FROM student,dept WHERE student.dept_id = dept.id ORDER BY student.id;
UPDATE student SET age = 21 WHERE id = 2;
DELETE FROM student WHERE id = 3;
SELECT COUNT(*) FROM student;
EXPLAIN SELECT name FROM student WHERE age = 21;
DESC student;
SQL
OUT=$("$BIN" -b --data_dir "$DATA" < "$ROOT/.smoke.sql")
grep -q '^Bob$' <<<"$OUT"
grep -q '^Alice$' <<<"$OUT"
grep -q '^2,2,91.75$\|^1,2,91.75$' <<<"$OUT" || grep -q '^1,2,91.75$' <<<"$OUT"
grep -q '^rows$' <<<"$OUT"
grep -q '^COUNT(\*)$' <<<"$OUT"
grep -q '^2$' <<<"$OUT"
grep -q '^plan$' <<<"$OUT"
grep -q '^PRIMARY KEY (id);$' <<<"$OUT"
grep -q '^FOREIGN KEY fk_dept(dept_id) REFERENCES dept(id);$' <<<"$OUT"
grep -q '^INDEX (age);$' <<<"$OUT"
rm -f "$ROOT/.smoke.sql"
rm -rf "$DATA"
echo smoke-ok
