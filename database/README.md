# 数据库脚本

| 文件 | 内容 | 计划完成 |
|---|---|---|
| `schema.sql` | 全部表 DDL（含外汇/加密共 12 个新增实体）、索引、视图、存储过程、触发器 | 第11周周四 |
| `seed.sql` | 初始化数据：币种、角色、系统限额、模拟商户、存款产品、投资产品、基金净值、加密资产、演示钱包地址 | 第11周周四 |
| `testdata.sql` | 测试数据：多用户、多账户、历史交易（供统计图表和性能测试使用） | 第11周周四 |

数据库名统一为 **`indbank`**。

## 约定

- **换行必须是 LF**。存储过程使用 `DELIMITER $$ ... $$` 块，CRLF 会让 MariaDB CLI 解析失败。仓库根 `.gitattributes` 已强制 `*.sql text eol=lf`。
- 全部表 `ENGINE=InnoDB`，字符集 `utf8mb4` / `utf8mb4_unicode_ci`。
- 金额 `DECIMAL(18,2)`；基金份额、净值、利率使用独立精度；加密资产数量 `DECIMAL(36,18)`。
- 由 root 账号执行 DDL；应用账号 `bank_app` 只有 `SELECT/INSERT/UPDATE/DELETE/EXECUTE/SHOW VIEW`。

## 执行

```bash
# 全量重建
bash scripts/wsl/db-reset.sh

# 单独执行某个脚本
sudo mariadb indbank < database/schema.sql
```
