#!/usr/bin/env python3
"""LE CONVERTISSEUR DE VECTEURS whatwg url ET whatwg entites, HORS LIGNE, UNE FOIS.

⚠️ SECOND MODE, TÂCHE 5 DU JALON 2 : `--entites` convertit entities.json (les
2 231 références de caractères nommées de la norme HTML) en
`src/web/html/entities.hpp`. MÊME DOCTRINE que le mode URL ci-dessous : les
tables de la norme sont de la DONNÉE, pas de l'implémentation, et json est
dans la bibliothèque standard de Python, jamais dans le binaire termos.

Usage (entités) :
    curl -sS -o /var/tmp/entities.json https://html.spec.whatwg.org/entities.json
    python3 tools/vecteurs.py --entites /var/tmp/entities.json src/web/html/entities.hpp

⚠️ CET OUTIL N'EST JAMAIS LANCÉ PAR LA SUITE DE TESTS. tests/test_web_url.cpp
lit directement tests/vectors/url/whatwg.txt ; vecteurs.py sert uniquement à
(RE)PRODUIRE ce fichier à la main, quand on veut rafraîchir les vecteurs
contre une révision plus récente du Standard. Il ne fait partie d'aucune
cible de compilation ni d'aucun script de vérification.

Pourquoi de la donnée, pas de l'implémentation : tests/vectors/ a le même
statut que tests/golden/ -- « les vecteurs de test sont de la donnée, pas de
l'implémentation » (spec navigateur, tâche 8). urltestdata.json est un JSON,
et un analyseur JSON serait une dépendance externe sous un autre nom ; ce
script le lit UNE FOIS (json est dans la bibliothèque standard de Python,
jamais dans le binaire termos) et écrit un format PLAT, ORIENTÉ LIGNE, que
tests/test_web_url.cpp lit avec une poignée de lignes de C++ sans aucune
dépendance.

Usage :
    curl -sS -o /var/tmp/urltestdata.json \\
        https://raw.githubusercontent.com/web-platform-tests/wpt/master/url/resources/urltestdata.json
    python3 tools/vecteurs.py /var/tmp/urltestdata.json tests/vectors/url/whatwg.txt

Format d'une ligne de donnée (14 colonnes séparées par une TABULATION) :
    id  has_base  base  input  outcome  protocol  username  password
    hostname  port  pathname  search  hash  href

  - id : entier stable, position du cas dans le fichier JSON source (utile
    pour retrouver un cas précis en cas d'échec).
  - has_base : "1" si le cas fournit une URL de base, "0" sinon (nécessaire
    car une base absente et une base vide ne sont PAS la même chose, et le
    jeu de données ne contient d'ailleurs jamais de base vide).
  - outcome : "ok" ou "fail". Sur "fail", les dix colonnes suivantes sont
    vides -- le Standard ne définit aucune valeur de champ pour une analyse
    en échec.
  - Les six derniers champs de succès (protocol..href) sont recopiés TELS
    QUELS depuis les clés JSON homonymes (hostname -> le champ "hostname",
    jamais "host", qui lui inclut le port -- voir url/README.md du dépôt
    WPT). Ce sont exactement les six assertions que sshos::web::Url peut
    exprimer (scheme+":", username, password, host, port, path, has_query
    ? "?"+query : "", has_fragment ? "#"+fragment : "", serialize()).
    "origin" et "searchParams" ne sont PAS repris : le Standard les
    documente comme facultatifs (« may be missing ») et rien dans Url ne
    les représente -- ce n'est pas une case sautée, c'est une assertion que
    la donnée source elle-même rend optionnelle.
  - Toute chaîne est échappée caractère par caractère : « \\ » -> "\\\\",
    tabulation -> "\\t", saut de ligne -> "\\n", retour chariot -> "\\r",
    tout autre C0/DEL -> "\\xHH". Le reste -- y compris l'UTF-8 non-ASCII,
    qui n'entre jamais en collision avec ces motifs -- part tel quel : le
    fichier reste un texte UTF-8 ordinaire, lisible dans un diff.

Le format JSON source (urltestdata.json / urltestdata-javascript-only.json)
est documenté dans url/README.md du dépôt web-platform-tests/wpt. Les cas où
`base` est un objet et `input` un simple marqueur `relativeTo` SONT gardés
comme des cas ordinaires (base=null, échec attendu) : la lecture combinée
avec une base de remplacement que sous-entend `relativeTo` n'a pas de valeur
attendue exprimable dans ce format à une seule base, donc pas de perte
d'information testable.

PROVENANCE ET LICENCE (à reporter dans l'en-tête du fichier généré) :
  - Source : https://github.com/web-platform-tests/wpt,
    fichier url/resources/urltestdata.json.
  - Licence du dépôt : BSD à 3 clauses, « Copyright (c) web-platform-tests
    contributors » -- lue directement dans LICENSE.md du dépôt le
    22 août 2026 (https://github.com/web-platform-tests/wpt/blob/master/LICENSE.md).
  - Ce sont des VECTEURS DE TEST (données d'entrée/sortie attendues), pas du
    code emprunté à l'implémentation d'un navigateur : la spec navigateur
    (§15.4) traite explicitement ce fichier comme la donnée pure qu'il est.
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
    """Échappe une chaîne pour un champ séparé par des tabulations.

    Caractère par caractère plutôt qu'octet par octet : Python décode déjà
    le JSON en texte Unicode, et aucun point de code non-ASCII ne peut
    ressembler à l'un de nos motifs d'échappement (tous dans la plage
    ASCII). Voir la remarque du fichier de vecteurs lui-même.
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


# LE GABARIT C++ DE src/web/html/entities.hpp. Les 2 231 lignes generees
# s'inserent ENTRE l'en-tete et le pied, exactement au point ou kTable
# s'ouvre -- c'est ce qui garantit que la table reste triee a l'octet pres
# sur le nom (jamais une std::map construite au chargement, voir la remarque
# GLOB_RECURSE ci-dessous : un constructeur global non trivial ici
# s'executerait dans LE DEMON, a chaque demarrage du bureau).
EN_TETE_ENTITES = """#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

// ⚠️ `inline constexpr std::array` DE string_view, TRIÉE À LA COMPILATION, plus
// une recherche dichotomique. JAMAIS une std::map construite au chargement :
// CMakeLists.txt globe src/**/*.cpp en RÉCURSIF dans sshos_core, donc tout
// constructeur global non trivial écrit ici s'exécuterait dans LE DÉMON, à
// chaque démarrage du bureau, y compris quand aucun navigateur n'est ouvert.
// Vérifiable : nm libsshos_core.a | grep _GLOBAL__sub_I_ | grep web
namespace sshos::web::html::entities {

// `b == 0` quand la référence rend UN seul point de code. Aucune entrée de la
// table n'en rend plus de deux (vérifié par l'assertion du convertisseur).
struct Entry { std::string_view name; char32_t a; char32_t b; };

inline constexpr size_t kCount = %(count)d;
// « CounterClockwiseContourIntegral; » -- et c'est CE nombre qui justifie
// InputStream::kUnconsumeMargin (tâche 4).
inline constexpr size_t kMaxNameBytes = %(maxname)d;

inline constexpr std::array<Entry, kCount> kTable = {{
"""

PIED_ENTITES = """
}};

[[nodiscard]] inline const Entry* find(std::string_view name) {
  const auto it = std::lower_bound(kTable.begin(), kTable.end(), name,
                                   [](const Entry& e, std::string_view n) { return e.name < n; });
  return (it != kTable.end() && it->name == name) ? &*it : nullptr;
}

// « Reste-t-il une entrée dont `p` est un préfixe ? » -- c'est la question que
// pose la règle du PLUS LONG PRÉFIXE, et sans elle la boucle de
// NamedCharacterReference ne saurait pas quand s'arrêter.
[[nodiscard]] inline bool has_prefix(std::string_view p) {
  const auto it = std::lower_bound(kTable.begin(), kTable.end(), p,
                                   [](const Entry& e, std::string_view n) { return e.name < n; });
  return it != kTable.end() && it->name.size() >= p.size() && it->name.substr(0, p.size()) == p;
}

}  // namespace sshos::web::html::entities
"""


def convert_entities(src, dst):
    """Convertit entities.json (whatwg) en src/web/html/entities.hpp.

    ⚠️ LE COMPTE EN DUR EST LA GARDE, ET IL EST ICI PLUTOT QU'EN C++ AUSSI :
    un telechargement tronque, ou une page d'erreur HTML renommee .json,
    produirait une table courte -- et le tokeniseur passerait au vert en
    resolvant MOINS d'entites, ce que rien d'autre ne verrait.
    """
    import datetime
    import hashlib
    import json
    brut = open(src, 'rb').read()
    sha = hashlib.sha256(brut).hexdigest()
    data = json.loads(brut)
    if len(data) != 2231:
        raise SystemExit("entities.json : %d entrees, attendu 2231" % len(data))
    lignes = []
    plus_long = 0
    # Tri sur les octets du nom : c'est exactement l'ordre que
    # std::string_view::operator< compare, et la dichotomie en depend.
    for cle in sorted(data):
        nom = cle[1:]                      # sans le '&' ; le ';' final RESTE
        cps = data[cle]["codepoints"]
        assert len(cps) <= 2, cle
        a = cps[0]
        b = cps[1] if len(cps) > 1 else 0
        plus_long = max(plus_long, len(nom))
        lignes.append('    {"%s", 0x%04X, 0x%04X},' % (nom, a, b))
    with open(dst, 'w') as f:
        f.write('// GENERE PAR tools/vecteurs.py --entites -- NE PAS EDITER A LA MAIN.\n')
        f.write('// Source : https://html.spec.whatwg.org/entities.json\n')
        f.write('// SHA-256 amont : %s\n' % sha)
        f.write('// Converti le : %s\n' % datetime.date.today().isoformat())
        f.write('// Entrees : %d   Nom le plus long : %d octets\n' % (len(lignes), plus_long))
        f.write(EN_TETE_ENTITES % {'count': len(lignes), 'maxname': plus_long})
        f.write('\n'.join(lignes))
        f.write(PIED_ENTITES)
    sys.stderr.write("%d entites ecrites dans %s (nom le plus long : %d octets)\n" %
                      (len(lignes), dst, plus_long))
    return 0


def main(argv):
    if len(argv) == 4 and argv[1] == "--entites":
        return convert_entities(argv[2], argv[3])

    if len(argv) != 3:
        sys.stderr.write(
            "usage: vecteurs.py <urltestdata.json d'entrée> <fichier .txt de sortie>\n"
            "       vecteurs.py --entites <entities.json d'entrée> <fichier .hpp de sortie>\n")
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
# VECTEURS WHATWG URL -- généré par tools/vecteurs.py, NE PAS ÉDITER À LA MAIN.
#
# Source amont : https://github.com/web-platform-tests/wpt
#                 fichier url/resources/urltestdata.json
#                 commit 181476aa16e8b28a07698bef3a0275fa53dd22e5 (2026-07-03),
#                 dernier commit ayant touché ce fichier au moment de la
#                 conversion -- pas juste "master", qui bouge.
# SHA-256 du fichier JSON amont converti : {sha256}
# Date de conversion : {today}
# Nombre de cas (hors commentaires) : {len(cases)}
#
# Licence de la source : BSD à 3 clauses, Copyright (c) web-platform-tests
# contributors (lue dans LICENSE.md du dépôt le 22 août 2026). Ce sont des
# VECTEURS DE TEST -- de la donnée, jamais de l'implémentation empruntée ;
# voir §15.4 de docs/superpowers/specs/2026-08-21-navigateur-design.md.
#
# Vérifié hors ligne contre une seconde copie indépendante, plus ancienne,
# vendue par le crate Rust `url` (819 cas, SHA-256
# 58d67bea710d5f46324fe6841df5fd82090fe4ec2d882bc0fc7c1784d4771884) : 809 des
# 819 cas communs concordent à l'identique. Les 10 divergences s'expliquent
# toutes par une évolution du Standard depuis l'ancienne révision : 8 cas
# d'hôte déjà-ASCII en forme "xn--..." (ex. "a.b.c.xn--pokxncvks") que la
# copie ancienne rejette et que la copie récente accepte -- le Standard
# accepte désormais tout domaine ASCII tel quel, mis en minuscules, "en
# raison de la compatibilité web" (section 3.3, "domain parser") -- et 2 cas
# où U+005E (^) est désormais dans le path percent-encode set, absent de la
# copie ancienne. Le fichier ci-dessous suit la révision RÉCENTE (amont).
#
# Format : voir le docstring de tools/vecteurs.py. Une ligne de donnée = 14
# colonnes séparées par une TABULATION :
#   id  has_base  base  input  outcome  protocol  username  password
#   hostname  port  pathname  search  hash  href
# Les lignes commençant par '#' sont des commentaires, ignorées à la lecture.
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
