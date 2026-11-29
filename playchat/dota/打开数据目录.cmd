@echo off
chcp 65001 >nul
set "D=%LOCALAPPDATA%\PlayChatIME\data"
if not exist "%D%\playchat-phrases.tsv" (
  echo # 自定义短语：每行 中文[Tab]English，保存后下一句生效，优先于模型。> "%D%\playchat-phrases.tsv"
  echo 我来抓	I will gank>> "%D%\playchat-phrases.tsv"
)
start "" "%D%"
