#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds catalog/catalog.json: public playlists by country. Needs Node.js for the Russian country names."""
import concurrent.futures
import json
import pathlib
import subprocess
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent.parent
ORG = "https://iptv-org.github.io/iptv/"
NEXUS = "https://dearbulut.github.io/iptv/playlists/"
FREE_TV = "https://raw.githubusercontent.com/Free-TV/IPTV/master/"
IPTVX = "https://iptvx.one/EPG_LITE"
FIRST = ["RU", "US", "UA", "BY", "KZ"]


def fetch(url):
    request = urllib.request.Request(url, headers={"User-Agent": "IcheIPTV-catalog"})
    with urllib.request.urlopen(request, timeout=40) as reply:
        return reply.read().decode("utf-8", "replace")


def entry(name, url, note="", epg=""):
    """A catalogue entry, or None when the list is gone or empty."""
    if url == "rutube:tv":  # made by the program itself, see src/core/RutubeTv.h
        return {"name": name, "url": url, "channels": 180, "note": note}
    try:
        text = (ROOT / "catalog" / url[8:]).read_text("utf-8") if url.startswith("builtin:") else fetch(url)
    except Exception:
        return None
    count = text.count("#EXTINF")
    if not count:
        return None
    item = {"name": name, "url": url, "channels": count}
    if note:
        item["note"] = note
    if epg:
        item["epg"] = epg
    return item


RUTUBE_NOTE = "официальные эфиры с программой, часть доступна только в России"
SPECIAL = {
    "RU": [
        ("Телеканалы RUTUBE", "rutube:tv", RUTUBE_NOTE, ""),
        ("Русские каналы", "https://frozenb079.github.io/iptv-ru/ru-best.m3u", "по одной ссылке на канал, группы на русском", IPTVX),
        ("Россия с телепрограммой", "https://raw.githubusercontent.com/davidarny/ru-iptv-epg/data/playlist.m3u", "каналы iptv-org с подобранной программой", ""),
        ("Россия: большой список", "https://ngrch.github.io/iptv/ru.m3u", "часть каналов доступна только в России", ""),
        ("Музыка и радио", "https://ngrch.github.io/iptv/music.m3u", "", ""),
        ("Каналы на русском языке", ORG + "languages/rus.m3u", "iptv-org, все страны", IPTVX),
    ],
    "US": [
        ("Сакраменто и Калифорния", "builtin:us-ca-sacramento.m3u", "проверенная подборка, местные каналы и новости", ""),
        ("Калифорния", ORG + "subdivisions/us-ca.m3u", "iptv-org", ""),
    ],
}
WORLD = [
    ("Весь мир: рабочие каналы", NEXUS + "online.m3u", "IPTV Nexus, нерабочие ссылки убирают", ""),
    ("Весь мир: iptv-org", ORG + "index.m3u", "самый полный список", ""),
    ("Весь мир: Free-TV", FREE_TV + "playlist.m3u8", "бесплатные каналы по странам", ""),
]
ADULT = [("AdultIPTV.net", "https://adultiptv.net/chs.m3u", "", "")]


def main():
    codes = [c["code"] for c in json.loads(fetch("https://iptv-org.github.io/api/countries.json"))]
    script = "const n=new Intl.DisplayNames(['ru'],{type:'region'});console.log(JSON.stringify(Object.fromEntries(%s.map(c=>[c,n.of(c==='UK'?'GB':c)]))))"
    names = json.loads(subprocess.run(["node", "-e", script % json.dumps(codes)], capture_output=True, check=True).stdout.decode("utf-8"))

    names["US"] = "США"

    with concurrent.futures.ThreadPoolExecutor(24) as pool:
        def section(code, name, lists):
            return code, name, [pool.submit(entry, *item) for item in lists]

        sections = [section("*", "Весь мир", WORLD)]
        rest = sorted((c for c in codes if c not in FIRST), key=lambda c: names[c].replace("Ё", "Е"))
        for code in FIRST + rest:
            lower = code.lower()
            sections.append(section(code, names[code], SPECIAL.get(code, []) + [
                (names[code] + ": iptv-org", ORG + f"countries/{lower}.m3u", "", ""),
                (names[code] + ": IPTV Nexus", NEXUS + f"country/{'gb' if lower == 'uk' else lower}.m3u", "с телепрограммой, нерабочие ссылки убирают", ""),
            ]))
        sections.append(section("18+", "18+", ADULT))
        result = []
        for code, name, futures in sections:
            lists = [item for item in (f.result() for f in futures) if item]
            if lists:
                result.append({"code": code, "name": name, "lists": lists})
    text = json.dumps(result, ensure_ascii=False, indent=1)
    (ROOT / "catalog" / "catalog.json").write_text(text + "\n", "utf-8", newline="\n")
    print(len(result), "sections,", sum(len(s["lists"]) for s in result), "playlists")


main()
