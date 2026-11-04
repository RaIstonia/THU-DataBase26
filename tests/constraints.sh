#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN="$ROOT/mydb"
DATA="$ROOT/.test-data"
rm -rf "$DATA"
"$BIN" -b --data_dir "$DATA" --init
cat > "$ROOT/.constraints.sql" <<'SQL'
CREATE DATABASE d;
USE d;
CREATE TABLE p (a INT NOT NULL, b INT NOT NULL, PRIMARY KEY (a,b));
CREATE TABLE c (id INT NOT NULL, a INT, b INT, u INT, PRIMARY KEY (id), FOREIGN KEY fk_ab(a,b) REFERENCES p(a,b) ON DELETE CASCADE ON UPDATE CASCADE, UNIQUE uq_u(u));
INSERT INTO p VALUES (1,2),(3,4);
INSERT INTO c VALUES (10,1,2,7),(11,3,4,NULL);
INSERT INTO c VALUES (12,1,2,7);
INSERT INTO c VALUES (13,8,9,8);
UPDATE p SET a = 5 WHERE a = 1 AND b = 2;
SELECT a,b FROM c WHERE id = 10;
DELETE FROM p WHERE a = 3 AND b = 4;
SELECT COUNT(*) FROM c;
SQL
OUT=$("$BIN" -b --data_dir "$DATA" < "$ROOT/.constraints.sql")
[[ $(grep -c '^!ERROR$' <<<"$OUT") -eq 2 ]]
grep -qi 'duplicate' <<<"$OUT"
grep -qi 'foreign' <<<"$OUT"
grep -q '^5,2$' <<<"$OUT"
grep -q '^1$' <<<"$OUT"
rm -f "$ROOT/.constraints.sql"
rm -rf "$DATA"
echo constraints-ok
