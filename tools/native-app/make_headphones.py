#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds native/app/res/headphones/opra.tsv from OPRA's database (https://github.com/opra-project/OPRA, data CC BY-SA 4.0).

    curl -sSfLO https://raw.githubusercontent.com/opra-project/OPRA/main/dist/database_v1.jsonl
    python3 -I tools/native-app/make_headphones.py database_v1.jsonl

One line a headphone: maker, model, who measured and made the curve, preamp dB, bands "T hz dB q;..." (T: p bell, l low shelf,
h high shelf). Of several curves for one model: oratory1990's own, else one from their measurement, else the first by name."""
import json, pathlib, sys

def rank(e):
    d = e["data"]
    a, t = d.get("author", ""), d.get("details", "")
    harman = 0 if "Harman" in t and "•" not in t else 1
    if a == "oratory1990":
        return (0, harman, e["id"])
    if "oratory1990" in t and "(" not in t:
        return (1, 0, e["id"])
    return (2, 0, e["id"])

def clean(s):
    return " ".join(str(s).split())

def main():
    vendors, products, eqs = {}, {}, {}
    for line in open(sys.argv[1], encoding="utf-8"):
        o = json.loads(line)
        if o["type"] == "vendor":
            vendors[o["id"]] = o["data"]["name"]
        elif o["type"] == "product":
            products[o["id"]] = o["data"]
        elif o["type"] == "eq" and o["data"].get("type") == "parametric_eq":
            eqs.setdefault(o["data"]["product_id"], []).append(o)
    out = []
    for pid, p in products.items():
        if pid not in eqs:
            continue
        e = min(eqs[pid], key=rank)["data"]
        kind = {"peak_dip": "p", "low_shelf": "l", "high_shelf": "h"}
        bands = ";".join("%s %g %g %g" % (kind[b["type"]], b["frequency"], b["gain_db"], b.get("q", 0.7))
                         for b in e["parameters"]["bands"] if b["type"] in kind)
        who = clean(e.get("author", "") + (", " + e["details"] if e.get("details") else ""))
        out.append("\t".join([clean(vendors.get(p.get("vendor_id"), p.get("vendor_id"))), clean(p["name"]), who,
                              "%g" % e["parameters"].get("gain_db", 0), bands]))
    out.sort(key=str.lower)
    to = pathlib.Path(__file__).resolve().parents[2] / "native/app/res/headphones/opra.tsv"
    to.write_text("\n".join(out) + "\n", encoding="utf-8")
    print(len(out), "headphones,", to.stat().st_size, "bytes")

main()
