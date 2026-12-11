# TSF preedit range regression test

Run from the repository root in a Visual Studio Developer Command Prompt with
`BOOST_ROOT` pointing to the Boost headers.

```bat
if not exist msbuild mkdir msbuild
cl /nologo /std:c++17 /EHsc /MT /utf-8 /Iinclude /I"%BOOST_ROOT%" /Fomsbuild\TestPreeditRange.obj /Femsbuild\TestPreeditRange.exe test\TestPreeditRange\TestPreeditRange.cpp ole32.lib
msbuild\TestPreeditRange.exe
```

The test uses the production range and caret helpers with a fake TSF text
store. It covers empty and nonempty ranges, hosts with and without ACP offsets,
UTF-16 surrogate pairs, boundary repairs and failures, and identical text at
different document positions. It also checks that Windows keyboard status
notifications do not switch Rime to ASCII mode without a shortcut. It can run
without installing Weasel.
