# Launcher emoji annotations

The launcher embeds a filtered derivative of Unicode Character Database 18.0.0
and CLDR 49 annotations. The table contains 3,732 rows with code points, English
and Romanian names, and keyword lists. Where the Romanian annotation is incomplete,
the picker uses the English name or keywords as available. Skin-tone rows require a corresponding unmodified
base and appear through the tone selector.

The build uses the checked-in table. It has no Unicode data package requirement.
Use the following command to regenerate the table from the Fedora packages
`unicode-ucd-18.0.0-2.fc45` and `cldr-emoji-annotation-49-1.fc45`.

```sh
python3 -I scripts/unicode/build_emoji_table.py
```

| Input path | SHA-256 |
|---|---|
| `/usr/share/unicode/ucd/emoji/emoji-data.txt` | `80d00f8e616a0ef27fd6b8de3b758c06383b5d917e2977709578e68baf733bf1` |
| `/usr/share/unicode/cldr/common/annotations/en.xml` | `14d0e9bb5003c085250df4ac7bd7ba1e26d92e74174d7a3a2f42dc16e07fb155` |
| `/usr/share/unicode/cldr/common/annotations/ro.xml` | `00da0cb6944195b3bf187fc59c96761b6db9c28c920e64300d157f2769604d29` |
| `/usr/share/unicode/cldr/common/annotationsDerived/en.xml` | `45ad38fe25451712e06e53d8d416a2fadac60526be466788939f58e2711c5a44` |
| `/usr/share/unicode/cldr/common/annotationsDerived/ro.xml` | `494e6a747ebce7bf01fcff85176726cfab9c15aa7e49cca93731eff85fb427f7` |

Both data sets use the Unicode License v3. Retain the package notices
in [CLDR-LICENSE.txt](CLDR-LICENSE.txt) and [UCD-LICENSE.txt](UCD-LICENSE.txt).
