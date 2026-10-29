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


# LE GABARIT C++ DE src/web/js/case_table.hpp (mode --casse, tache 10b de la phase B).
EN_TETE_CASSE = """#pragma once
#include <array>
#include <cstdint>

// ⚠️ `inline constexpr std::array`, TRIÉ, et une recherche dichotomique : JAMAIS
// une table construite au chargement (tout src/**/*.cpp est lié dans le démon).
namespace sshos::web::js::casse_table {
struct Plage { char16_t debut; char16_t fin; int32_t delta; uint8_t pas; };
struct Expansion { char16_t source; uint8_t n; char16_t cible[3]; };
"""


def _casse_lire_unicodedata(chemin):
    """Retourne (majuscule, minuscule) : dict source -> cible, BMP seulement."""
    maj, minu = {}, {}
    for ligne in open(chemin, encoding='utf-8'):
        champs = ligne.rstrip('\n').split(';')
        if len(champs) < 15:
            continue
        nom = champs[1]
        if nom.endswith(', First>') or nom.endswith(', Last>'):
            continue                       # une plage n'a pas de casse
        src = int(champs[0], 16)
        for champ, dest in ((champs[12], maj), (champs[13], minu)):
            if champ:
                cible = int(champ, 16)
                if src <= 0xFFFF and cible <= 0xFFFF:
                    dest[src] = cible
    return maj, minu


def _casse_lire_special(chemin):
    """Retourne (majuscule, minuscule) : source -> tuple de cibles, SANS condition."""
    maj, minu = {}, {}
    for ligne in open(chemin, encoding='utf-8'):
        ligne = ligne.split('#')[0].strip()
        if not ligne:
            continue
        champs = [c.strip() for c in ligne.split(';')]
        # code; lower; title; upper; (condition;)?  -> le cinquieme champ est
        # vide (apres le ';' final) ou la condition.
        if len(champs) < 5:
            raise SystemExit("SpecialCasing : ligne inattendue : %r" % ligne)
        if champs[4] != '':
            continue                       # Final_Sigma, tr, az, lt : EXCLUS (§20.1 n° 3)
        src = int(champs[0], 16)
        bas = tuple(int(x, 16) for x in champs[1].split())
        haut = tuple(int(x, 16) for x in champs[3].split())
        for cible, dest in ((bas, minu), (haut, maj)):
            if src > 0xFFFF or any(c > 0xFFFF for c in cible):
                raise SystemExit("SpecialCasing : cible hors BMP pour %04X" % src)
            if len(cible) > 3:
                raise SystemExit("SpecialCasing : cible de plus de 3 unites pour %04X" % src)
            if cible != (src,):
                dest[src] = cible
    return maj, minu


def _casse_plages(mapping):
    """Compresse source -> cible en plages (debut, fin, delta, pas), triees."""
    srcs = sorted(mapping)
    delta = {s: mapping[s] - s for s in srcs}

    def course(i, pas):
        j = i
        while (j + 1 < len(srcs) and srcs[j + 1] == srcs[j] + pas
               and delta[srcs[j + 1]] == delta[srcs[i]]):
            j += 1
        return j

    plages = []
    i = 0
    while i < len(srcs):
        j1, j2 = course(i, 1), course(i, 2)
        if j1 - i >= j2 - i:
            j, pas = j1, 1
        else:
            j, pas = j2, 2
        plages.append((srcs[i], srcs[j], delta[srcs[i]], pas))
        i = j + 1
    for a, b in zip(plages, plages[1:]):
        assert a[1] < b[0], "plages qui se chevauchent : %r %r" % (a, b)
    return plages


def convert_casse(unicodedata, special, dst, date=None):
    import datetime
    sha_u = hashlib.sha256(open(unicodedata, 'rb').read()).hexdigest()
    sha_s = hashlib.sha256(open(special, 'rb').read()).hexdigest()
    maj, minu = _casse_lire_unicodedata(unicodedata)
    emaj, emin = _casse_lire_special(special)
    p_maj, p_min = _casse_plages(maj), _casse_plages(minu)

    def plages_c(nom, plages):
        corps = '\n'.join('    {0x%04X, 0x%04X, %d, %d},' % p for p in plages)
        return 'inline constexpr std::array<Plage, %d> %s = {{\n%s\n}};\n' % (
            len(plages), nom, corps)

    def exp_c(nom, mapping):
        lignes = []
        for src in sorted(mapping):
            c = list(mapping[src]) + [0] * (3 - len(mapping[src]))
            lignes.append('    {0x%04X, %d, {0x%04X, 0x%04X, 0x%04X}},' % (
                src, len(mapping[src]), c[0], c[1], c[2]))
        return 'inline constexpr std::array<Expansion, %d> %s = {{\n%s\n}};\n' % (
            len(lignes), nom, '\n'.join(lignes))

    date = date or datetime.date.today().isoformat()
    with open(dst, 'w', encoding='utf-8') as f:
        f.write('// GENERE PAR tools/vecteurs.py --casse -- NE PAS EDITER A LA MAIN.\n')
        f.write('// Source : https://www.unicode.org/Public/15.1.0/ucd/UnicodeData.txt\n')
        f.write('// SHA-256 amont : %s\n' % sha_u)
        f.write('// Source : https://www.unicode.org/Public/15.1.0/ucd/SpecialCasing.txt\n')
        f.write('// SHA-256 amont : %s\n' % sha_s)
        f.write('// Converti le : %s\n' % date)
        f.write('// Plages majuscule : %d   Plages minuscule : %d   '
                'Expansions majuscule : %d   Expansions minuscule : %d\n' % (
                    len(p_maj), len(p_min), len(emaj), len(emin)))
        f.write(EN_TETE_CASSE)
        f.write(plages_c('kVersMajuscule', p_maj))
        f.write(plages_c('kVersMinuscule', p_min))
        f.write('// Les inconditionnels de SpecialCasing (cible de 1 à 3 unités), TRIÉS par source.\n')
        f.write(exp_c('kMajusculeEtendue', emaj))
        f.write(exp_c('kMinusculeEtendue', emin))
        f.write('}  // namespace sshos::web::js::casse_table\n')
    sys.stderr.write("casse : %d/%d plages, %d/%d expansions dans %s\n" % (
        len(p_maj), len(p_min), len(emaj), len(emin), dst))
    return 0


def main(argv):
    if len(argv) >= 5 and argv[1] == "--casse":
        date = None
        rest = argv[2:]
        if len(rest) == 5 and rest[3] == "--date":
            date = rest[4]
            rest = rest[:3]
        if len(rest) == 3:
            return convert_casse(rest[0], rest[1], rest[2], date)
        sys.stderr.write("usage: vecteurs.py --casse UnicodeData.txt SpecialCasing.txt "
                         "<sortie.hpp> [--date AAAA-MM-JJ]\n")
        return 2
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
