@echo off
rem Removes DS2WeaponMod from the game folder. Recycle mod weapons in game and save BEFORE running this.
cd /d "%~dp0.."
tasklist /FI "IMAGENAME eq DS2.exe" | find /I "DS2.exe" >nul && (echo Close the game first. & pause & exit /b 1)
for %%F in (ds2_weaponmod.asi DS2WeaponMod.json DS2WeaponMod.log DS2WeaponMod_symbols.tsv) do if exist "%%F" del "%%F"
echo Removed the mod files. Now delete the DS2WeaponMod folder too (this script lives in it).
echo version.dll (Ultimate ASI Loader) was left in place: other mods may use it. Delete it too if none do.
pause
