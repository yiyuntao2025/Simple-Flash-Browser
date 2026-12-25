@echo off
setlocal
cd /d "%~dp0"
if not defined QTDIR if exist "D:\Qt\5.15.2\msvc2019_64" set "QTDIR=D:\Qt\5.15.2\msvc2019_64"
if not defined QTDIR if exist "C:\Qt\5.15.2\msvc2019_64" set "QTDIR=C:\Qt\5.15.2\msvc2019_64"
if defined QTDIR set "PATH=%QTDIR%\bin;%PATH%"
cargo run --release -- %*
