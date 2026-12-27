import subprocess
import tempfile
from pathlib import Path

with tempfile.TemporaryDirectory() as tmp:
    sql = ['CREATE DATABASE demo;', 'USE demo;']
    for name, size in [('shorts', 10), ('longs', 900)]:
        sql.append(f'CREATE TABLE {name} (id INT, body VARCHAR(1000));')
        for i in range(500):
            sql.append(f"INSERT INTO {name} VALUES ({i},'{ 'a' * size }');")
    output = subprocess.run(['./mydb', '-b', '--data_dir', tmp], text=True,
                            input='\n'.join(sql), capture_output=True, check=True)
    if '!ERROR' in output.stdout:
        raise RuntimeError(output.stdout)
    for path in Path(tmp).rglob('*.dat'):
        print(path.name, path.stat().st_size, 'bytes', path.stat().st_size // 8192, 'pages')
