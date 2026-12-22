# Localization tools

U7Revisited reimplements the original usecode as Lua scripts in `Data/Scripts`, so the
dialogue there is English. These tools build a language pack from a **translated original
`STATIC/USECODE`** (for example a fan translation you own), without shipping any of its text.

The engine side (`Source/U7Localization.*`) works like this:

* `language = de` in `Data/engine.cfg` selects `Data/Lang/de/`. The default is `en` (no change).
* Any file below `Data/Lang/<lang>/` overrides the file at the same path below `Data/`
  (`Scripts/*.lua`, `Fonts/*.ttf`). Other relative paths work too: `Data/Lang/<lang>/Images/GUI/gumps.png`
  overrides `Images/GUI/gumps.png`.
* `Data/Lang/<lang>/strings.txt` translates engine UI text: menu and option labels, GUI widgets
  (through `SetGuiTextTranslator` in Geist), HUD, stats panel tabs, item tooltips, console messages
  and words the engine hands to scripts (`him`/`her`, `Milord`/`Milady`). One `English=Translation`
  per line; text without an entry stays as written.
* `Data/Lang/<lang>/names.txt` translates shown item names. Each line is a raw `STATIC/TEXT.FLX`
  entry, a tab and its translation (same `article/name//plural` format). Engine logic keeps using
  the original names.
* GUI fonts and sprite sheets from `.ghost` files load through the language pack too.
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

# 4. UI text (German example in Tools/localization/de/strings.txt)
cp Tools/localization/de/strings.txt Redist/Data/Lang/de/strings.txt

# 5. Item names from the English and the translated TEXT.FLX
python3 Tools/localization/item_names.py /path/to/english/STATIC/TEXT.FLX \
    /path/to/translated/STATIC/TEXT.FLX Redist/Data/Lang/de/names.txt
```

For German, step 1 can take `--extra Tools/localization/de/extra_dialogue.txt`: translations of
texts that U7Revisited added itself (barks, shop lists, new books), which no usecode file contains.

`translate.py` pairs every usecode function in `Data/usecode.dis` with the same function in
the translated `USECODE` binary, and maps their strings in code order. Long strings are also
split at paragraph (`~~`) and page (`*`) breaks, as the Lua scripts usually do. It then replaces the
string literals of each Lua script and writes the result to `Data/Lang/<lang>/Scripts`. Single-word
literals are only translated when the script uses them as answers, and literals used for logic, such
as `type(v) == "number"`, are left alone. A literal that is only part of a usecode string gets the
matching sentences of the translation, and a lightly edited one (typo fixed, shortened with "...")
is matched by similarity. Anything else is reported as missing and stays English; `--extra` covers it.
Scripts in `KEEP_ORIGINAL` (the sign word lists) are left untranslated.

`ucmap.py` holds the byte to character table of the translation (`DE_CHARS` covers the
German fan translation's umlaut codes). Add a table for other languages.

Keep the English `STATIC/TEXT.FLX` in the game data: some engine code matches object names.
