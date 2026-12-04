import json, sys, urllib.request, datetime
repos = ["YaLTeR/niri", "noctalia-dev/noctalia", "swaywm/swaylock", "Alexays/Waybar",
         "catppuccin/palette", "enkia/tokyo-night-vscode-theme", "folke/tokyonight.nvim", "nordtheme/nord",
         "morhetz/gruvbox", "gruvbox-community/gruvbox", "dracula/dracula-theme", "rose-pine/palette",
         "sainnhe/everforest", "atom/one-dark-syntax", "atom/one-light-syntax", "rebelot/kanagawa.nvim",
         "altercation/solarized"]
def get(url):
    req = urllib.request.Request(url, headers={"User-Agent": "jgt-task1-research", "Accept": "application/vnd.github+json"})
    with urllib.request.urlopen(req, timeout=15) as r:
        return json.load(r)
print(f"# captured {datetime.datetime.now().isoformat(timespec='seconds')}; source: api.github.com (unauthenticated, public metadata)")
for r in repos:
    try:
        m = get(f"https://api.github.com/repos/{r}")
        lic = (m.get("license") or {}).get("spdx_id")
        line = f"{r:34s} licence={lic} archived={m.get('archived')} pushed={m.get('pushed_at','')[:10]}"
        if r in ("YaLTeR/niri", "noctalia-dev/noctalia", "swaywm/swaylock"):
            try:
                rel = get(f"https://api.github.com/repos/{r}/releases/latest")
                line += f" latest_release={rel.get('tag_name')} published={rel.get('published_at','')[:10]}"
            except Exception as e:
                line += f" latest_release=ERR({e})"
        print(line)
    except Exception as e:
        print(f"{r:34s} ERROR {e}")
