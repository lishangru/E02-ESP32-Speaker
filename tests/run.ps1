$env:Path="C:\msys64\ucrt64\bin;"+$env:Path
Set-Location $PSScriptRoot
python gen.py
if($LASTEXITCODE){throw 'vectors'}
g++ -Wall -Wextra -Werror -std=c++17 test.cpp -o test.exe
if($LASTEXITCODE){throw 'compiler'}
./test.exe
if($LASTEXITCODE){throw 'native tests'}
python vectors.py
