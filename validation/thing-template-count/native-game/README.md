# Reproduce the GetThingTemplateCount highest-slot case

This diagnostic runs once in the native Windows engine as the original Nar Shaddaa multiplayer level loads in single-player mode. It uses the stock `ghost` template. The package contains the diagnostic COG and a Python 3.8+ episode builder. Use your own Jedi Knight data and a separate OpenJKDF2 test installation.

1. Put `make_episode.py` and `ctcount.cog` next to each other. In the game installation directory, run the following command, substituting the script path as needed. The builder creates a new episode and requires an unused output filename.

   ```powershell
   python C:\path\to\make_episode.py .\Episode\JK1MP.GOB .\Episode\CtProbe.gob
   ```

2. From the same installation directory, run the Windows engine being tested.

   ```powershell
   .\openjkdf2-64.exe -sp -autostart -episode CtProbe -map m2 -debug log -verbose 2 -devMode
   ```

3. Read the game console between `TCOUNT BASE` and `TCOUNT END`. Each `TCOUNT LIMIT HIGH ORACLE VERB` line precedes four integers. They give the allocated slot count, highest occupied slot, independent count of live matching ghosts, and the COG verb result in that order. The two `TCOUNT CREATED` lines give the exact newly allocated indices.

The probe scans every allocated slot with GetThingType and GetThingTemplate. Two CreateThing calls then allocate fresh ghosts above the level’s previous highest occupied slot. In a corrected build the verb matches the independent count all three times. A build with the exclusive loop omits the newest ghost in each of the last two checks. This is a level-load test of the native game and COG interpreter. It uses one process.
