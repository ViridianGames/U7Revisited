# Localization tools

U7Revisited reimplements the original usecode as Lua scripts in `Data/Scripts`, so the
dialogue there is English. These tools build a language pack from a **translated original
`STATIC/USECODE`** (for example a fan translation you own), without shipping any of its text.

The engine side (`Source/U7Localization.*`) works like this:

* `language = de` in `Data/engine.cfg` selects `Data/Lang/de/`. The default is `en` (no change).
* Any file below `Data/Lang/<lang>/` overrides the file at the same path below `Data/`
  (`Scripts/*.lua`, `Fonts/*.ttf`). Other relative paths work too: `Data/Lang/<lang>/Images/GUI/gumps.png`
  overrides `Images/GUI/gumps.png`.
* `Data/Lang/<lang>/strings.txt` translates engine UI words, e.g. `Yes=Ja` and `No=Nein`.
* TTF fonts are loaded with printable ASCII plus Latin-1 (umlauts, accents) instead of ASCII only.

## Building a language pack

```sh
# 1. Translate the Lua scripts (needs Data/usecode.dis from the repo)
python3 Tools/localization/translate.py Redist /path/to/translated/STATIC/USECODE de \
    --report missing_de.txt

# 2. Add the missing glyphs to the pixel fonts (needs fontTools)
for f in Redist/Data/Fonts/*.ttf; do
  python3 Tools/localization/add_glyphs.py "$f" "Redist/Data/Lang/de/Fonts/$(basename "$f")"
done

# 3. Translated gump graphics (Yes/No buttons, save/load/quit prompts; needs Pillow and numpy)
python3 Tools/localization/localize_gumps.py /path/to/english/STATIC /path/to/translated/STATIC \
    Redist/Images/GUI/gumps.png Redist/GUI Redist/Data/Lang/de/Images/GUI/gumps.png

# 4. UI words
printf 'Yes=Ja\nNo=Nein\n' > Redist/Data/Lang/de/strings.txt
```

`translate.py` pairs every usecode function in `Data/usecode.dis` with the same function in
the translated `USECODE` binary, and maps their strings in code order. Long strings are also
split at paragraph (`~~`) and page (`*`) breaks, as the Lua scripts usually do. It then replaces the
string literals of each Lua script and writes the result to `Data/Lang/<lang>/Scripts`. Single-word
literals are only translated when the script uses them as answers, and literals used for logic, such
as `type(v) == "number"`, are left alone. Strings the scripts rewrote by hand are reported as missing
and stay English.

`ucmap.py` holds the byte to character table of the translation (`DE_CHARS` covers the
German fan translation's umlaut codes). Add a table for other languages.

Keep the English `STATIC/TEXT.FLX` in the game data: some engine code matches object names.
