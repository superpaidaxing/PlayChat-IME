# PlayChat 云端中转（可选，自建）

公开发布的安装包**不带云端**，纯本机翻译即可使用。想让长句走大模型的人，可以自己部署这个中转：

```
输入法 worker ──HTTPS + Bearer 令牌──▶ 你的 nginx /playchat/ ──▶ 127.0.0.1:8795 relay.mjs ──▶ MiniMax Chat API
```

- 大模型 Key 只放在服务器的 `/etc/playchat-relay/env`（600），客户端只拿到一个可吊销的 PlayChat 令牌。
- 进程由 systemd 托管，专用系统用户 `playchat`，`MemoryMax=128M`、`CPUQuota=50%`、`ProtectSystem=strict`；零 npm 依赖，Node 16 起即可。
- 降延迟：每句同时发 2 路，取先返回的那路；1.5 秒没回来补发 1 路；遇到上游 429 后 60 秒内降为单路。默认每日上限 3000 次上游调用，每分钟 30 次（见 `relay.mjs` 顶部的环境变量）。
- 术语提示：客户端按自己的词库（含同音错字）生成 `hints`（最多 16 条“中文=English”），中转校验格式后放进提示词；没带 hints 的老客户端用中转目录里的 `dota_terms.json` / `dota_slang.tsv`。
- 隐私：journal 只记耗时和调用次数。只有设置了 `PLAYCHAT_LOG_DIR` 且客户端开着翻译日志时，句子才会写入该目录的 `cloud-translations.jsonl`；不想留就不要设这个变量（把 service 里的那一行删掉）。

## 部署

```bash
sudo MINIMAX_API_KEY=... PLAYCHAT_TOKENS=$(openssl rand -hex 24) bash deploy/install.sh
# 然后把 deploy/nginx-playchat.snippet 加进你的 HTTPS server 块，nginx -t && systemctl reload nginx
```

## 让客户端连上

改安装目录下的 `translator/cloud.json`：

```json
{ "enabled": true, "endpoint": "https://<你的域名或IP>/playchat/v1/translate",
  "token": "<上面生成的令牌>", "ca": "<自签证书 PEM；用公共 CA 证书时也要填该证书链>",
  "budgetMs": 2500, "connectMs": 800, "minHan": 8 }
```

客户端只信任 `ca` 里这张证书。云端 2.5 秒没回来、断网或令牌失效，都会自动退回本机翻译，不影响打字。

## 运维

- 健康检查：`curl -k https://<host>/playchat/healthz`
- 日志：`journalctl -u playchat-relay -f`
- 吊销令牌：改 `/etc/playchat-relay/env` 的 `PLAYCHAT_TOKENS`（逗号分隔多个），`systemctl restart playchat-relay`。
- 测试：`node --test playchat/tests/relay.test.mjs playchat/tests/cloud.test.mjs`
