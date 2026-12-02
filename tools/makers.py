#!/usr/bin/env python3
"""Make firmware/src/makers.h: the address IDs (OUIs) of common makers, from the IEEE list,
and what kind of maker each is: a camera maker, a phone and computer maker, or other.

    curl -L -o data/oui.csv https://standards-oui.ieee.org/oui/oui.csv
    python3 tools/makers.py data/oui.csv

The first three bytes of a fixed address say who made the device. The full list has about
40,000 entries; this keeps only the makers whose devices turn up at home, so it fits in a
few KB.
"""

# Camera makers: their devices on the network are probably cameras.
CAMERAS = ["Hikvision", "Dahua", "Ezviz", "Wyze", "Arlo", "Ring", "Reolink", "Amcrest", "Axis",
           "Uniview", "Lorex", "Swann", "Canary", "Hanwha", "Vivotek", "Blink", "Yi"]
# Phone and computer makers: uploading is ordinary for them (video calls, backups).
COMPUTERS = ["Apple", "Samsung", "Google", "Intel", "Dell", "Lenovo", "Microsoft", "HP", "Huawei",
             "OnePlus", "Oppo", "Vivo", "Asus", "Sony", "LG", "Liteon", "Foxconn"]
import csv
import re
import sys

# Short name: pattern for the registered organisation names.
MAKERS = {
    # cameras
    "Hikvision": r"Hikvision",
    "Dahua": r"Dahua",
    "Ezviz": r"Ezviz",
    "Wyze": r"^Wyze",
    "Arlo": r"^Arlo Tech",
    "Ring": r"^Ring LLC",
    "Reolink": r"^Reolink",
    "Amcrest": r"^Amcrest",
    "Axis": r"^Axis Communications",
    "Uniview": r"Uniview",
    "Lorex": r"^Lorex",
    "Swann": r"^Swann",
    "Canary": r"^Canary Connect",
    "Hanwha": r"^Hanwha",
    "Vivotek": r"^Vivotek",
    "Blink": r"^Blink by Amazon",
    "Yi": r"Xiaoyi Technology",
    # phones and computers
    "Apple": r"^Apple,? Inc",
    "Samsung": r"^Samsung Electro",
    "Google": r"^Google,? (Inc|LLC)|^Nest Labs",
    "Intel": r"^Intel (Corporate|Corporation)",
    "Dell": r"^Dell ",
    "Lenovo": r"^Lenovo|^Motorola Mobility",
    "Microsoft": r"^Microsoft",
    "HP": r"^Hewlett[ -]Packard|^HP Inc",
    "Huawei": r"^Huawei",
    "OnePlus": r"^OnePlus",
    "Oppo": r"OPPO",
    "Vivo": r"^vivo Mobile",
    "Asus": r"^ASUSTek",
    "Sony": r"^Sony ",
    "LG": r"^LG Electronics|^LG Innotek",
    "Liteon": r"^Liteon|^Lite-On",
    "Foxconn": r"^Hon Hai|^Foxconn|Fugui Precision",
    # other: gadgets, speakers, routers, and the Wi-Fi modules inside many cheap cameras
    "Espressif": r"^Espressif",
    "Tuya": r"Tuya",                      # mostly smart plugs and lights, some cameras
    "Xiaomi": r"Xiaomi",
    "TP-Link": r"^TP-LINK|^TP-Link",
    "Amazon": r"^Amazon Technologies|^Amazon\.com",
    "Sonos": r"^Sonos",
    "Roku": r"^Roku",
    "Realtek": r"^Realtek",
    "AzureWave": r"^AzureWave",
    "FN-Link": r"^FN-LINK",
    "Bouffalo": r"Bouffalo",
    "Beken": r"^Beken",
    "Ingenic": r"^Ingenic Semi",
    "Sigmastar": r"Sigmastar",
    "MediaTek": r"^MediaTek",
    "Murata": r"^Murata",
    "Ubiquiti": r"^Ubiquiti",
    "Tenda": r"Tenda",
    "D-Link": r"^D-Link",
    "Casa Systems": r"^Casa Systems",
    "NetComm": r"^NetComm",
    "Netgear": r"^NETGEAR",
    "Philips": r"^Philips Lighting|^Signify",
    "Tesla": r"^Tesla",
}


def main():
    names = list(MAKERS)
    assert set(CAMERAS) | set(COMPUTERS) <= set(names)
    pats = [re.compile(MAKERS[n], re.I) for n in names]
    rows = []
    for r in csv.DictReader(open(sys.argv[1], encoding="utf-8")):
        if r["Registry"] != "MA-L":
            continue
        for i, p in enumerate(pats):
            if p.search(r["Organization Name"].strip()):
                rows.append((int(r["Assignment"], 16), i))
                break
    rows.sort()
    used = {i for _, i in rows}
    out = ["// Made by tools/makers.py from the IEEE OUI list: address IDs of common makers.",
           "#pragma once",
           "#include <stdint.h>",
           "static const char *MAKER_NAME[] = {" + ", ".join(f'"{n}"' for n in names) + "};",
           "// c: camera maker, p: phone and computer maker, o: other",
           'static const char MAKER_KIND[] = "' + "".join(
               "c" if n in CAMERAS else "p" if n in COMPUTERS else "o" for n in names) + '";',
           f"enum {{ NMAKERS = {len(names)}, NOUIS = {len(rows)} }};",
           "// Each entry: the three address bytes << 8 | maker. Sorted.",
           "static const uint32_t OUIS[NOUIS] = {"]
    for k in range(0, len(rows), 6):
        out.append("  " + ", ".join(f"0x{o:06X}{i:02X}" for o, i in rows[k:k + 6]) + ",")
    out.append("};")
    open("firmware/src/makers.h", "w").write("\n".join(out) + "\n")
    print(f"{len(rows)} address IDs, {len(used)} of {len(names)} makers found")
    for i, n in enumerate(names):
        if i not in used:
            print("  not found:", n)


if __name__ == "__main__":
    main()
