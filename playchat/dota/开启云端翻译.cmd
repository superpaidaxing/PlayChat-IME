@echo off
chcp 65001 >nul
set "D=%LOCALAPPDATA%\PlayChatIME\data"
if exist "%D%\cloud-off" del "%D%\cloud-off"
if exist "%D%\cloud-state.json" del "%D%\cloud-state.json"
echo 已开启云端增强（默认就是开启的）：8 个字以上的长句会同时发给云端翻译，2.5 秒内回来就用云端译文，
echo 否则自动用本机译文。断网时自动只用本机翻译。
pause
