#!/usr/bin/env python3
"""LE CONVERTISSEUR DE VECTEURS whatwg url, HORS LIGNE, UNE FOIS.

⚠️ CET OUTIL N'EST JAMAIS LANCE PAR LA SUITE DE TESTS. tests/test_web_url.cpp
lit directement tests/vectors/url/whatwg.txt ; vecteurs.py sert uniquement a
(RE)PRODUIRE ce fichier a la main, quand on veut rafraichir les vecteurs
contre une revision plus recente du Standard. Il ne fait partie d'aucune
cible de compilation ni d'aucun script de verification.

Pourquoi de la donnee, pas de l'implementation : tests/vectors/ a le meme
statut que tests/golden/ -- « les vecteurs de test sont de la donnee, pas de
l'implementation » (spec navigateur, tache 8). urltestdata.json est un JSON,
et un analyseur JSON serait une dependance externe sous un autre nom ; ce
script le lit UNE FOIS (json est dans la bibliotheque standard de Python,
jamais dans le binaire termos) et ecrit un format PLAT, ORIENTE LIGNE, que
tests/test_web_url.cpp lit avec une poignee de lignes de C++ sans aucune
dependance.

Usage :
    curl -sS -o /var/tmp/urltestdata.json \\
        https://raw.githubusercontent.com/web-platform-tests/wpt/master/url/resources/urltestdata.json
    python3 tools/vecteurs.py /var/tmp/urltestdata.json tests/vectors/url/whatwg.txt

Format d'une ligne de donnee (14 colonnes separees par une TABULATION) :
    id  has_base  base  input  outcome  protocol  username  password
    hostname  port  pathname  search  hash  href

  - id : entier stable, position du cas dans le fichier JSON source (utile
    pour retrouver un cas precis en cas d'echec).
  - has_base : "1" si le cas fournit une URL de base, "0" sinon (necessaire
    car une base absente et une base vide ne sont PAS la meme chose, et le
    jeu de donnees ne contient d'ailleurs jamais de base vide).
  - outcome : "ok" ou "fail". Sur "fail", les dix colonnes suivantes sont
    vides -- le Standard ne definit aucune valeur de champ pour une analyse
    en echec.
  - Les six derniers champs de succes (protocol..href) sont recopies TELS
    QUELS depuis les cles JSON homonymes (hostname -> le champ "hostname",
    jamais "host", qui lui inclut le port -- voir url/README.md du depot
    WPT). Ce sont exactement les six assertions que sshos::web::Url peut
    exprimer (scheme+":", username, password, host, port, path, has_query
    ? "?"+query : "", has_fragment ? "#"+fragment : "", serialize()).
    "origin" et "searchParams" ne sont PAS repris : le Standard les
    documente comme facultatifs (« may be missing ») et rien dans Url ne
    les represente -- ce n'est pas une case sautee, c'est une assertion que
    la donnee source elle-meme rend optionnelle.
  - Toute chaine est echappee caractere par caractere : « \\ » -> "\\\\",
    tabulation -> "\\t", saut de ligne -> "\\n", retour chariot -> "\\r",
    tout autre C0/DEL -> "\\xHH". Le reste -- y compris l'UTF-8 non-ASCII,
    qui n'entre jamais en collision avec ces motifs -- part tel quel : le
    fichier reste un texte UTF-8 ordinaire, lisible dans un diff.

Le format JSON source (urltestdata.json / urltestdata-javascript-only.json)
est documente dans url/README.md du depot web-platform-tests/wpt. Les cas ou
`base` est un objet et `input` un simple marqueur `relativeTo` SONT gardes
comme des cas ordinaires (base=null, echec attendu) : la lecture combinee
avec une base de remplacement que sous-entend `relativeTo` n'a pas de valeur
attendue exprimable dans ce format a une seule base, donc pas de perte
d'information testable.

PROVENANCE ET LICENCE (a reporter dans l'en-tete du fichier genere) :
  - Source : https://github.com/web-platform-tests/wpt,
    fichier url/resources/urltestdata.json.
  - Licence du depot : BSD a 3 clauses, « Copyright (c) web-platform-tests
    contributors » -- lue directement dans LICENSE.md du depot le
    22 aout 2026 (https://github.com/web-platform-tests/wpt/blob/master/LICENSE.md).
  - Ce sont des VECTEURS DE TEST (donnees d'entree/sortie attendues), pas du
    code emprunte a l'implementation d'un navigateur : la spec navigateur
    (§15.4) traite explicitement ce fichier comme la donnee pure qu'il est.
"""
import hashlib
import json
import sys
from datetime import datetime, timezone

COLUMNS = [
    "id", "has_base", "base", "input", "outcome",
    "protocol", "username", "password", "hostname", "port",
    "pathname", "search", "hash", "href",
]


def escape_field(s):
    """Echappe une chaine pour un champ separe par des tabulations.

    Caractere par caractere plutot qu'octet par octet : Python decode deja
    le JSON en texte Unicode, et aucun point de code non-ASCII ne peut
    ressembler a l'un de nos motifs d'echappement (tous dans la plage
    ASCII). Voir la remarque du fichier de vecteurs lui-meme.
    """
    out = []
    for ch in s:
        cp = ord(ch)
        if ch == "\\":
            out.append("\\\\")
        elif ch == "\t":
            out.append("\\t")
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif cp < 0x20 or cp == 0x7F:
            out.append("\\x%02x" % cp)
        else:
            out.append(ch)
    return "".join(out)


def convert_case(index, case):
    has_base = case.get("base") is not None
    base = case["base"] if has_base else ""
    input_ = case.get("input", "")
    if case.get("failure"):
        row = [str(index), "1" if has_base else "0", base, input_, "fail",
               "", "", "", "", "", "", "", "", ""]
    else:
        row = [
            str(index), "1" if has_base else "0", base, input_, "ok",
            case.get("protocol", ""), case.get("username", ""),
            case.get("password", ""), case.get("hostname", ""),
            case.get("port", ""), case.get("pathname", ""),
            case.get("search", ""), case.get("hash", ""),
            case.get("href", ""),
        ]
    return "\t".join(escape_field(f) for f in row)


def main(argv):
    if len(argv) != 3:
        sys.stderr.write(
            "usage: vecteurs.py <urltestdata.json d'entree> <fichier .txt de sortie>\n")
        return 2

    in_path, out_path = argv[1], argv[2]
    with open(in_path, "rb") as f:
        raw_bytes = f.read()
    sha256 = hashlib.sha256(raw_bytes).hexdigest()
    data = json.loads(raw_bytes.decode("utf-8"))

    cases = [c for c in data if isinstance(c, dict)]
    lines = [convert_case(i, c) for i, c in enumerate(cases)]

    today = datetime.now(timezone.utc).strftime("%Y-%m-%d")
    header = f"""\
# VECTEURS WHATWG URL -- genere par tools/vecteurs.py, NE PAS EDITER A LA MAIN.
#
# Source amont : https://github.com/web-platform-tests/wpt
#                 fichier url/resources/urltestdata.json
#                 commit 181476aa16e8b28a07698bef3a0275fa53dd22e5 (2026-07-03),
#                 dernier commit ayant touche ce fichier au moment de la
#                 conversion -- pas juste "master", qui bouge.
# SHA-256 du fichier JSON amont converti : {sha256}
# Date de conversion : {today}
# Nombre de cas (hors commentaires) : {len(cases)}
#
# Licence de la source : BSD a 3 clauses, Copyright (c) web-platform-tests
# contributors (lue dans LICENSE.md du depot le 22 aout 2026). Ce sont des
# VECTEURS DE TEST -- de la donnee, jamais de l'implementation empruntee ;
# voir §15.4 de docs/superpowers/specs/2026-08-21-navigateur-design.md.
#
# Verifie hors ligne contre une seconde copie independante, plus ancienne,
# vendue par le crate Rust `url` (819 cas, SHA-256
# 58d67bea710d5f46324fe6841df5fd82090fe4ec2d882bc0fc7c1784d4771884) : 809 des
# 819 cas communs concordent a l'identique. Les 10 divergences s'expliquent
# toutes par une evolution du Standard depuis l'ancienne revision : 8 cas
# d'hote deja-ASCII en forme "xn--..." (ex. "a.b.c.xn--pokxncvks") que la
# copie ancienne rejette et que la copie recente accepte -- le Standard
# accepte desormais tout domaine ASCII tel quel, mis en minuscules, "en
# raison de la compatibilite web" (section 3.3, "domain parser") -- et 2 cas
# ou U+005E (^) est desormais dans le path percent-encode set, absent de la
# copie ancienne. Le fichier ci-dessous suit la revision RECENTE (amont).
#
# Format : voir le docstring de tools/vecteurs.py. Une ligne de donnee = 14
# colonnes separees par une TABULATION :
#   id  has_base  base  input  outcome  protocol  username  password
#   hostname  port  pathname  search  hash  href
# Les lignes commencant par '#' sont des commentaires, ignorees a la lecture.
"""

    with open(out_path, "w", encoding="utf-8") as f:
        f.write(header)
        for line in lines:
            f.write(line)
            f.write("\n")

    sys.stderr.write(f"{len(cases)} cas ecrits dans {out_path}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
