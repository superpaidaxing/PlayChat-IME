@echo off
chcp 65001 >nul
set "D=%LOCALAPPDATA%\PlayChatIME\data"
set "F=%D%\playchat-terms.tsv"
if not exist "%D%" mkdir "%D%"
if not exist "%F%" (
  > "%F%" echo # PlayChat 自定义词表：一行一个，中文写法 [Tab键] 英文。优先级最高，保存后下一句翻译就生效。
  >> "%F%" echo # 例子（行首的 # 去掉才生效）：
  >> "%F%" echo #老奶奶	Snapfire
  >> "%F%" echo #天火	SS
)
echo 正在打开自定义词表：%F%
echo 每行：中文写法、Tab 键、英文。保存后下一句翻译就生效，不用重启。
start "" notepad "%F%"
