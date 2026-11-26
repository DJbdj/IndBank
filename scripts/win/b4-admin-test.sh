#!/usr/bin/env bash
# B4 管理端补测（显式 Windows 路径 jar，避免 /tmp 歧义）；输出落盘 /e/tmp/b4adm.out
set -u
J='E:\tmp\adm2.txt'
OUT=/e/tmp/b4adm.out
: > "$OUT"
say() { echo "$@" >> "$OUT"; }

say "=== self-disable (expect 40001) ==="
curl.exe -s -m 10 -b "$J" -w ' HTTP=%{http_code}\n' -X PUT \
  http://localhost:8080/api/v1/admin/users/a6ebb775-e5c2-11f1-963f-40c2ba4c92eb/status \
  -H 'Content-Type: application/json' -d '{"status":"DISABLED"}' >> "$OUT" 2>&1

say "=== disable demo_b (expect 200) ==="
curl.exe -s -m 10 -b "$J" -w ' HTTP=%{http_code}\n' -X PUT \
  http://localhost:8080/api/v1/admin/users/a6ebba8d-e5c2-11f1-963f-40c2ba4c92eb/status \
  -H 'Content-Type: application/json' -d '{"status":"DISABLED"}' >> "$OUT" 2>&1

say "=== demo_b login (expect 40301) ==="
curl.exe -s -m 10 -w ' HTTP=%{http_code}\n' -X POST \
  http://localhost:8080/api/v1/auth/login -H 'Content-Type: application/json' \
  -d '{"username":"demo_b","password":"Demo@12345"}' >> "$OUT" 2>&1

say "=== admin users still alive (expect 200) ==="
curl.exe -s -m 10 -b "$J" -o /dev/null -w 'HTTP=%{http_code}\n' \
  'http://localhost:8080/api/v1/admin/users?page=1&size=1' >> "$OUT" 2>&1

say "=== enable demo_b (expect 200) ==="
curl.exe -s -m 10 -b "$J" -o /dev/null -w 'HTTP=%{http_code}\n' -X PUT \
  http://localhost:8080/api/v1/admin/users/a6ebba8d-e5c2-11f1-963f-40c2ba4c92eb/status \
  -H 'Content-Type: application/json' -d '{"status":"ACTIVE"}' >> "$OUT" 2>&1

say "=== jar tail ==="
tail -1 /e/tmp/adm2.txt >> "$OUT" 2>&1
say "DONE"