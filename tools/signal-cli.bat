@echo off
rem Runs signal-cli with the Java 25 runtime unpacked next to it (signal-cli 0.14 needs Java 25;
rem the system Java stays as it is). Use this instead of signal-cli-0.14.9\bin\signal-cli.bat.
set "JAVA_HOME=%~dp0jdk-25.0.5+8-jre"
"%~dp0signal-cli-0.14.9\bin\signal-cli.bat" %*
