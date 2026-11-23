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

## 生成管线（schema.sql 不要手改）

`schema.sql` 由 DBML 事实源自动生成 + 精修。改动表结构必须走以下流程，保证 E-R 图（dbdiagram.io）、DDL 与系统设计报告表结构三方一致：

1. 改 `docs/design/schema.dbml`（55 实体 + 关系 + 索引；CHECK/视图/触发器/存储过程在 `database/tools/schema_append.sql`）。
2. 导出初稿（@dbml/cli 装在仓库外 `.scratch/dbml-tool`，不入项目依赖）：
   `dbml2sql --mysql docs/design/schema.dbml -o ../.scratch/schema-draft-mysql.sql`
3. 精修生成：`python database/tools/refine_schema.py [draft] [dbml] [append] [out]`（缺省即上述路径）。
   注入 ENGINE/utf8mb4/CHECK/时间戳默认值，自 DBML 重建命名外键与索引（dbml2sql 的 1:1 Ref 方向不可靠，一律弃用其 FK 输出），追加视图/触发器/存储过程段。
4. WSL Kali 验证：`bash scripts/wsl/db-reset.sh`（root；DDL 后 bank_app 只有 DML+EXECUTE）。

## 执行

```bash
# 全量重建
bash scripts/wsl/db-reset.sh

# 单独执行某个脚本
sudo mariadb indbank < database/schema.sql
```
