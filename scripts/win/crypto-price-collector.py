#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""CP12 加密货币价格采集器（Windows 侧运行，纯标准库）。

背景：后端 GET /crypto/prices 只读 crypto_price（经 v_latest_crypto_price 取每资产
MAX(price_id)），没有外源写入。本脚本每轮为 BTC/ETH 各 INSERT 一行价格快照。

数据源：OKX /api/v5/market/ticker 为主（必须带自定义 User-Agent，默认 python UA 返回 403），
失败重试 3 次后切 Binance /api/v3/ticker/price 备源（仅价格，bid/ask 为 NULL）。
CoinGecko 在本环境超时，不使用。

写库：经 `wsl -d kali-linux` + mariadb CLI（mirrored 网络 127.0.0.1:3306）。
凭据读 backend/config.json 的 db_clients[0]；密码经 MYSQL_PWD + WSLENV 传入，
不进命令行、不进日志。

数值口径：USDT≈USD，直接按 USD 参与折算。
cny_reference_price = price × usd_cny_rate，用 decimal.Decimal 计算并 quantize 到 8 位小数。
全程不使用 float；SQL 中的数值均为经 Decimal 校验的十进制字符串字面量。

market_ts：OKX ts（毫秒，UTC）+8h 后写成 naive 字符串 'YYYY-MM-DD HH:MM:SS.mmm'，
与库内上海墙钟 NOW(3) 口径一致。Binance 无时间戳，取本机当前时间按同口径换算。

只 INSERT 不 UPDATE：(source,symbol,market_ts) 唯一键天然不冲突，视图取最新行。

用法：
  python scripts/win/crypto-price-collector.py --selftest   # 只测网络与配置，不写库
  python scripts/win/crypto-price-collector.py --once       # 采集一轮后退出（0=成功，非0=失败）
  python scripts/win/crypto-price-collector.py --loop 60    # 调试：每 60 秒循环
"""
import argparse
import datetime
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request
from decimal import Decimal, InvalidOperation

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CFG = os.path.join(REPO, "backend", "config.json")
LOG_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "logs")

OKX_URL = "https://www.okx.com/api/v5/market/ticker?instId={inst}"
BINANCE_URL = "https://api.binance.com/api/v3/ticker/price?symbol={sym}"
USER_AGENT = "IndBank-PriceCollector/1.0"
# (asset_code, OKX instId, Binance symbol)
ASSETS = [("BTC", "BTC-USDT", "BTCUSDT"), ("ETH", "ETH-USDT", "ETHUSDT")]
WSL_DISTRO = "kali-linux"
OKX_RETRIES = 3
CST = datetime.timezone(datetime.timedelta(hours=8))
CNY_QUANT = Decimal("0.00000001")
RATE_RE = re.compile(r"^\d{1,10}(\.\d{1,12})?$")
TOKEN_RE = re.compile(r"^[A-Za-z0-9_\-]{1,64}$")


def log(msg):
    print(f"[{datetime.datetime.now().strftime('%Y-%m-%d %H:%M:%S')}] {msg}", flush=True)


def db_creds():
    with open(CFG, encoding="utf-8") as f:
        c = json.load(f)["db_clients"][0]
    return c["user"], c["passwd"], c.get("dbname", "indbank")


def http_json(url):
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(req, timeout=15) as r:
        status = r.status
        data = json.loads(r.read().decode("utf-8"))
    return status, data


def dec(value, name):
    """把接口返回的字符串校验为正的 Decimal；不经过 float。"""
    try:
        d = Decimal(str(value))
    except (InvalidOperation, ValueError):
        raise RuntimeError(f"{name} 不是合法十进制数: {value!r}")
    if not d.is_finite() or d <= 0:
        raise RuntimeError(f"{name} 必须为正数: {value!r}")
    return d


def ms_to_cst_str(ts_ms):
    """毫秒时间戳（UTC）→ +8h naive 字符串，毫秒 3 位。纯整数运算。"""
    ts_ms = int(ts_ms)
    t = datetime.datetime.fromtimestamp(ts_ms // 1000, tz=datetime.timezone.utc).astimezone(CST)
    return t.strftime("%Y-%m-%d %H:%M:%S.") + f"{ts_ms % 1000:03d}"


def fetch_okx(inst):
    status, data = http_json(OKX_URL.format(inst=inst))
    if data.get("code") != "0" or not data.get("data"):
        raise RuntimeError(f"OKX code={data.get('code')} msg={data.get('msg')}")
    t = data["data"][0]
    price = dec(t["last"], "last")
    bid = dec(t["bidPx"], "bidPx") if t.get("bidPx") else None
    ask = dec(t["askPx"], "askPx") if t.get("askPx") else None
    return {"source": "okx", "symbol": inst, "price": price, "bid": bid, "ask": ask,
            "market_ts": ms_to_cst_str(t["ts"]), "http": status}


def fetch_binance(sym):
    status, data = http_json(BINANCE_URL.format(sym=sym))
    price = dec(data["price"], "price")
    now_ms = int(time.time() * 1000)
    return {"source": "binance", "symbol": sym, "price": price, "bid": None, "ask": None,
            "market_ts": ms_to_cst_str(now_ms), "http": status}


def fetch_price(asset_code, inst, sym):
    """OKX 重试 3 次，失败切 Binance；二者都失败抛 RuntimeError。"""
    last_err = None
    for attempt in range(1, OKX_RETRIES + 1):
        try:
            return fetch_okx(inst)
        except (urllib.error.URLError, OSError, RuntimeError, KeyError, ValueError) as e:
            last_err = e
            log(f"{asset_code} OKX 第 {attempt}/{OKX_RETRIES} 次失败: {e}")
            if attempt < OKX_RETRIES:
                time.sleep(2)
    log(f"{asset_code} OKX 不可用，切换 Binance 备源")
    try:
        return fetch_binance(sym)
    except (urllib.error.URLError, OSError, RuntimeError, KeyError, ValueError) as e:
        raise RuntimeError(f"{asset_code} OKX 与 Binance 均失败（OKX: {last_err}；Binance: {e}）")


def run_mariadb(sql, user, passwd, dbname, batch=False):
    env = dict(os.environ)
    env["MYSQL_PWD"] = passwd
    env["WSLENV"] = "MYSQL_PWD"
    opts = "-N -B " if batch else ""
    cmd = ["wsl", "-d", WSL_DISTRO, "-e", "bash", "-c",
           f"mariadb -h127.0.0.1 -u{user} {opts}{dbname}"]
    p = subprocess.run(cmd, input=sql.encode("utf-8"), env=env,
                       capture_output=True, timeout=60)
    if p.returncode != 0:
        # 只取 stderr 前 200 字符；mariadb 报错不含密码
        raise RuntimeError(f"mariadb exit={p.returncode}: {p.stderr.decode('utf-8', 'replace')[:200].strip()}")
    return p.stdout.decode("utf-8", "replace")


def read_fx(user, passwd, dbname):
    """取 USD→CNY 折算价快照 (rate: Decimal, batch_id: str)。"""
    out = run_mariadb("SELECT usd_cny_rate, batch_id FROM v_usd_reference_rate LIMIT 1;",
                      user, passwd, dbname, batch=True).strip()
    if not out:
        raise RuntimeError("v_usd_reference_rate 无数据，无法折算 CNY 参考价")
    parts = out.splitlines()[0].split("\t")
    if len(parts) != 2 or not RATE_RE.match(parts[0]) or not TOKEN_RE.match(parts[1]):
        raise RuntimeError("v_usd_reference_rate 返回格式异常")
    rate = Decimal(parts[0])
    if rate <= 0:
        raise RuntimeError("usd_cny_rate 必须为正数")
    return rate, parts[1]


def sql_scalar(v):
    """Decimal/None → SQL 字面量（十进制字符串，不经 float）。"""
    return "NULL" if v is None else format(v, "f")


def sql_batch(v):
    return v if v.isdigit() else "'" + v + "'"  # TOKEN_RE 已限定字符集，无需转义


def build_insert(asset_code, quote, rate, batch_id):
    cny = (quote["price"] * rate).quantize(CNY_QUANT)
    sql = (
        "INSERT INTO crypto_price "
        "(asset_id,source,symbol,quote_currency,price,bid_price,ask_price,"
        "usd_cny_rate,fx_batch_id,cny_reference_price,market_ts,collected_at) VALUES ("
        f"(SELECT asset_id FROM crypto_asset WHERE asset_code='{asset_code}'),"
        f"'{quote['source']}','{quote['symbol']}','USDT',"
        f"{sql_scalar(quote['price'])},{sql_scalar(quote['bid'])},{sql_scalar(quote['ask'])},"
        f"{sql_scalar(rate)},{sql_batch(batch_id)},{format(cny, 'f')},"
        f"'{quote['market_ts']}',NOW(3));"
    )
    return sql, cny


def collect_once():
    user, passwd, dbname = db_creds()
    quotes = []
    for asset_code, inst, sym in ASSETS:
        q = fetch_price(asset_code, inst, sym)
        quotes.append((asset_code, q))
    rate, batch_id = read_fx(user, passwd, dbname)
    log(f"折算价快照 usd_cny_rate={rate} batch_id={batch_id}")
    stmts = []
    for asset_code, q in quotes:
        sql, cny = build_insert(asset_code, q, rate, batch_id)
        stmts.append(sql)
        log(f"{asset_code} source={q['source']} price={q['price']} cny={cny} market_ts={q['market_ts']}")
    run_mariadb("\n".join(stmts) + "\n", user, passwd, dbname)
    log(f"写库成功：{len(stmts)} 行")


def selftest():
    ok = True
    try:
        user, passwd, dbname = db_creds()
        log(f"config.json 可读：db_clients[0] user={user} dbname={dbname}（密码已隐藏，长度检查 {'通过' if passwd else '为空'}）")
        ok = ok and bool(passwd)
    except (OSError, KeyError, IndexError, ValueError) as e:
        log(f"config.json 读取失败: {type(e).__name__}: {e}")
        ok = False
    for asset_code, inst, sym in ASSETS:
        try:
            q = fetch_okx(inst)
            log(f"OKX {inst} HTTP {q['http']} last={q['price']} bid={q['bid']} ask={q['ask']} market_ts={q['market_ts']}")
        except Exception as e:  # noqa: BLE001 自检需展示任意失败原因
            log(f"OKX {inst} 失败: {e}")
            ok = False
        try:
            q = fetch_binance(sym)
            log(f"Binance {sym} HTTP {q['http']} price={q['price']}")
        except Exception as e:  # noqa: BLE001
            log(f"Binance {sym} 失败: {e}")
            ok = False
    log("selftest " + ("通过" if ok else "失败"))
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description="CP12 加密货币价格采集器")
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--once", action="store_true", help="采集一轮后退出")
    g.add_argument("--loop", type=int, metavar="N", help="调试：每 N 秒循环")
    g.add_argument("--selftest", action="store_true", help="只测网络与配置，不写库")
    args = ap.parse_args()

    try:
        os.makedirs(LOG_DIR, exist_ok=True)  # 供计划任务日志重定向
    except OSError as e:
        log(f"日志目录创建失败（不影响采集）: {e}")

    if args.selftest:
        return selftest()
    if args.once:
        try:
            collect_once()
            return 0
        except Exception as e:  # noqa: BLE001 退出码需反映任意失败
            log(f"采集失败: {e}")
            return 1
    if args.loop < 1:
        log("--loop 参数须 ≥ 1")
        return 2
    while True:
        try:
            collect_once()
        except Exception as e:  # noqa: BLE001
            log(f"本轮失败: {e}")
        time.sleep(args.loop)


if __name__ == "__main__":
    sys.exit(main())
