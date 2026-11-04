#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN="$ROOT/mydb"
DATA="$ROOT/.test-data"
rm -rf "$DATA"
"$BIN" -b --data_dir "$DATA" --init
cat > "$ROOT/.optional.sql" <<'SQL'
CREATE DATABASE x;
USE x;
CREATE TABLE a (id INT NOT NULL, v INT, s VARCHAR(20), d DATE, PRIMARY KEY (id));
INSERT INTO a VALUES (1,10,'alpha','2026-01-01'),(2,20,'alphabet','2026-01-02'),(3,20,NULL,'2026-01-03'),(4,30,'beta','2026-01-04');
SELECT id FROM a WHERE s LIKE 'alpha%' ORDER BY id;
SELECT id FROM a WHERE s IS NULL;
SELECT v,COUNT(*),SUM(id),MIN(id),MAX(id),AVG(id) FROM a GROUP BY v ORDER BY v;
SELECT id FROM a WHERE id IN (SELECT id FROM a WHERE v = 20) ORDER BY id;
SELECT id FROM a WHERE id = (SELECT id FROM a WHERE v = 10);
SELECT id FROM a ORDER BY id DESC LIMIT 2 OFFSET 1;
SQL
OUT=$("$BIN" -b --data_dir "$DATA" < "$ROOT/.optional.sql")
grep -q '^1$' <<<"$OUT"
grep -q '^2$' <<<"$OUT"
grep -q '^3$' <<<"$OUT"
grep -q '^20,2,5,2,3,2.50$' <<<"$OUT"
rm -f "$ROOT/.optional.sql"
rm -rf "$DATA"
echo optional-ok
