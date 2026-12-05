# WMP12 SMTC Plugin

simple background COM plugin for Windows Media Player 12 that hooks it up to the Windows 10/11 SMTC

it gives WMP modern treatment it deserve like media control and lets it be able to be seen by external apps

## howtobuild

it compiles with vs2022 and cmake, may compile on MSYS2 too. btw WMP12 on win10/11 ltsc is 32bit so get the 32bit binary

```cmd
cmake -S . -B build-x86 -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-x86
```

if you for whatever reason want to use the 64bit one

```cmd
cmake -S . -B build-x64 -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-x64
```

## howtoinstall

open cmd as admin and register the dll

x86:

```cmd
%SystemRoot%\SysWOW64\regsvr32.exe "build-x86\wmp_smtc.dll"
```

x64:

```cmd
%SystemRoot%\System32\regsvr32.exe "build-x64\wmp_smtc.dll"
```

to uninstall, same thing with `/u`:

```cmd
%SystemRoot%\SysWOW64\regsvr32.exe /u "build-x86\wmp_smtc.dll"
```

restart WMP after registering. if it doesnt turn on by itself go to Tools -> Plug-ins -> Background and enable "Modern Windows Media Controls (SMTC)".