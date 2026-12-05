# WMP12 SMTC Plugin

simple background COM plugin for Windows Media Player 12 that hooks it up to the Windows 10/11 SMTC

it gives WMP modern treatment it deserve like media control and lets it be able to be seen by external apps

![musicpresencedemo](./assets/musicplayerdemo.png)

![SMTC](./assets/SMTC.png)

## app detection support
- [Pano Scrobbler](https://github.com/kawaiiDango/pano-scrobbler)
- [Music Presence](https://github.com/ungive/discord-music-presence)

probably more!
## howtobuild

it compiles with vs2022 and cmake, may compile on MSYS2 too. btw WMP12 on win10/11 ltsc is 32bit so get the 32bit binary

```cmd
cmake -S . -B build-x86 -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-x86
```

if for whatever reason you want to use the 64bit one

```cmd
cmake -S . -B build-x64 -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-x64
```

## howtoinstall

get from releases, unzip and open cmd as admin and register the dll

x86:

```cmd
%SystemRoot%\SysWOW64\regsvr32.exe "wmp_smtc_x86.dll"
```

x64:

```cmd
%SystemRoot%\System32\regsvr32.exe "wmp_smtc_x64.dll"
```

to uninstall, same thing with `/u`:

```cmd
%SystemRoot%\SysWOW64\regsvr32.exe /u "wmp_smtc.dll"
```

restart WMP after registering. if it doesnt turn on by itself go to Tools -> Plug-ins -> Background and enable "SMTC for WMP"

![plugin](./assets/pluginmenu.png)
