import json, sys
d = json.load(sys.stdin)["results"]
v = sorted({"%s-%s/%s" % (x["pkgver"], x["pkgrel"], x["repo"]) for x in d if x["arch"] in ("x86_64", "any")})
print(" ".join(v) or "NOT-IN-OFFICIAL-REPOS")
