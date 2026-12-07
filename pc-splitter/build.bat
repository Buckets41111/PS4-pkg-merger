@echo off
rem Uses the C# compiler included with Windows (.NET Framework 4) - nothing to install.
"%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /optimize+ /target:exe /out:"%~dp0PkgSplitter.exe" "%~dp0PkgSplitter.cs"
