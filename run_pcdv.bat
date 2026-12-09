@echo off
setlocal
rem CloudSentry (PCDV) one-click launcher - Release build only.
rem Do NOT run the old Debug build: it mixes Debug Qt with Release SARibbonBar.dll
rem and crashes with "Must construct a QApplication before a QWidget".
set "QT_BIN=D:\SoftwareData\Qt6_5_3\6.5.3\msvc2019_64\bin"
set "OPENCV_BIN=E:\Hexagon\TubeInspectSimu\3rdparty\OpenCV"
set "PATH=%QT_BIN%;%OPENCV_BIN%;%PATH%"
cd /d "E:\Hexagon\ni_ai\out\bin"
start "" "pcdv.exe"
endlocal
