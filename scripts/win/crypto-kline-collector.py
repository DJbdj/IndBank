#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""CP11 K线采集器（Windows 侧运行）。

架构取舍（接口清单 §6.17 登记）：Kali 运行环境 CoinGecko/OKX 被 DNS 污染
不可达（CP7 实测），Windows 侧可达（本脚本探针 200）。故采集在 Windows 跑，
写库经 WSL mariadb CLI（mirrored 网络 127.0.0.1:3306 直连 Kali DB）。
后端只读 crypto_kline 提供 /crypto/klines；K线为行情可视化非交易依据。

源：OKX 单源 /api/v5/market/candles（CoinGecko OHLC 粒度 30min/4h/4d
与目标周期不符，不做备源——勘察纠偏登记）。
周期：1m/5m/1H/1Dutc → interval_minutes 1/5/60/1440；UTC 桶口径。
写库：INSERT ... ON DUPLICATE KEY UPDATE（UK asset+interval+bucket+source），
未收盘桶照写、下轮覆盖（repaint 正常）。

凭据：读 backend/config.json db_clients[0]（与电池同款），密码经 WSLENV
MYSQL_PWD 传入 WSL，不上命令行、不回显。bank_app 库级 DML 授权足够，无需 sudo。

用法：
  python scripts/win/crypto-kline-collector.py --once     # 单次回填 4 周期×2 资产
  python scripts/win/crypto-kline-collector.py --watch 60 # 每 60s 增量循环
"""
import argparse
import datetime
import json
import os
import subprocess
import sys
import time
import urllib.request

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CFG = os.path.join(REPO, "backend", "config.json")
OKX = "https://www.okx.com/api/v5/market/candles"
ASSETS = [("BTC", "BTC-USDT"), ("ETH", "ETH-USDT")]
BARS = [(1, "1m"), (5, "5m"), (60, "1H"), (1440, "1Dutc")]
LIMIT = 300
WSL_DISTRO = "kali-linux"


def log(msg):
    print(f"[{datetime.datetime.now().strftime('%H:%M:%S')}] {msg}", flush=True)


def db_creds():
    with open(CFG, encoding="utf-8") as f:
        c = json.load(f)["db_clients"][0]
    return c["user"], c["passwd"], c.get("dbname", "indbank")


def fetch_okx(inst_id, bar):
    url = f"{OKX}?instId={inst_id}&bar={bar}&limit={LIMIT}"
    req = urllib.request.Request(url, headers={"User-Agent": "IndBank-KlineCollector/1.0"})
    with urllib.request.urlopen(req, timeout=20) as r:
        data = json.loads(r.read().decode("utf-8"))
    if data.get("code") != "0":
        raise RuntimeError(f"OKX code={data.get('code')} msg={data.get('msg')}")
    return data["data"]  # 新→旧；[ts, o, h, l, c, vol, ...]


def rows_to_sql(asset_code, interval, rows):
    """纯 ASCII SQL（数字/代码），无编码风险。bucket_ts=UTC 桶起点。"""
    values = []
    for r in rows:
        ts_ms = int(r[0])
        bucket = datetime.datetime.fromtimestamp(ts_ms / 1000, tz=datetime.timezone.utc)
        b = bucket.strftime("%Y-%m-%d %H:%M:%S.") + f"{bucket.microsecond // 1000:03d}"
        o, h, l, c = r[1], r[2], r[3], r[4]
        vol = r[5] if len(r) > 5 else "0"
        values.append(
            f"((SELECT asset_id FROM crypto_asset WHERE asset_code='{asset_code}'),"
            f"{interval},'{b}',{o},{h},{l},{c},{vol},'USDT','okx',NOW(3))"
        )
    if not values:
        return None
    return (
        "INSERT INTO crypto_kline "
        "(asset_id,interval_minutes,bucket_ts,open,high,low,close,volume,quote_currency,source,collected_at) "
        "VALUES " + ",".join(values) +
        " ON DUPLICATE KEY UPDATE open=VALUES(open),high=VALUES(high),low=VALUES(low),"
        "close=VALUES(close),volume=VALUES(volume),collected_at=VALUES(collected_at);"
    )


def write_db(sql, user, passwd, dbname):
    env = dict(os.environ)
    env["MYSQL_PWD"] = passwd
    env["WSLENV"] = "MYSQL_PWD"
    cmd = ["wsl", "-d", WSL_DISTRO, "-e", "bash", "-c",
           f"mariadb -h127.0.0.1 -u{user} {dbname}"]
    p = subprocess.run(cmd, input=sql.encode("utf-8"), env=env,
                       capture_output=True, timeout=60)
    if p.returncode != 0:
        raise RuntimeError(f"mariadb exit={p.returncode}: {p.stderr.decode('utf-8', 'replace')[:200]}")


def collect_once(user, passwd, dbname):
    total = 0
    for asset_code, inst_id in ASSETS:
        for interval, bar in BARS:
            for attempt in range(3):
                try:
                    rows = fetch_okx(inst_id, bar)
                    sql = rows_to_sql(asset_code, interval, rows)
                    if sql:
                        write_db(sql, user, passwd, dbname)
                        total += len(rows)
                    log(f"{asset_code} {bar}: {len(rows)} 根 upsert")
                    break
                except Exception as e:
                    if attempt == 2:
                        log(f"{asset_code} {bar}: 失败（重试耗尽）{e}")
                    else:
                        time.sleep(2)
            time.sleep(0.3)  # OKX 限频 20 次/2s，留余量
    return total


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--once", action="store_true", help="单次回填后退出")
    ap.add_argument("--watch", type=int, default=0, metavar="N", help="每 N 秒循环")
    args = ap.parse_args()
    user, passwd, dbname = db_creds()
    if args.once or not args.watch:
        n = collect_once(user, passwd, dbname)
        log(f"单次完成：{n} 根")
        return
    log(f"循环模式：每 {args.watch}s")
    while True:
        try:
            collect_once(user, passwd, dbname)
        except Exception as e:
            log(f"循环异常：{e}")
        time.sleep(args.watch)


if __name__ == "__main__":
    main()