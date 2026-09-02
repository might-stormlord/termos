#!/usr/bin/env python3
"""L'ATTEIGNABILITE PAR L'EDITEUR DE LIENS -- « l'outil qui manque » (§15.2
de la spec maitresse du navigateur).

balayage.py trouve les FONCTIONS sans appelant, par le texte. Il ne peut pas
trouver « le fichier brotli.cpp ENTIER n'est jamais atteint parce que
Content-Encoding: br n'est jamais demande ». A l'echelle d'un navigateur,
c'est ce second cas qui va se produire.

Le principe : compiler avec -ffunction-sections -fdata-sections, RELIER LES
OBJETS UN A UN (jamais l'archive : un membre d'archive que personne ne tire
n'entre pas dans le lien, ne produit donc AUCUNE section a jeter, donc
AUCUNE ligne a lire -- c'est-a-dire que le cas brotli.cpp, le seul que cet
outil existe pour trouver, disparaitrait en silence), puis demander a
l'editeur de liens ce qu'il a jete : -Wl,--gc-sections -Wl,--print-gc-sections.

    python3 tools/atteignabilite.py            # la liste
    python3 tools/atteignabilite.py --strict   # sort 1 si la liste n'est pas vide
    python3 tools/atteignabilite.py --essai    # L'EPREUVE, contre un retrait connu

⚠️ IL LIE `termos`, JAMAIS `termos_tests`. Lier le binaire de test garde tout
vivant : c'est precisement l'illusion qui a cache vingt-quatre defauts.
MESURE, PAS SUPPOSE (jalon 2, tache 0) : sur l'arbre ou le retrait connu est
applique, lier termos sort `sshos::web::Interrupt::reset()` -- et lier
termos_tests ne la sort PAS (tests/test_web_interrupt.cpp l'appelle deux
fois, l. 133 et 146) et sort a la place `sshos::web::run_renderer(int)`, qui
est le point d'entree de production du moteur. Le binaire de test rend donc,
sur le meme arbre, un FAUX NEGATIF et un FAUX POSITIF.

⚠️ IL LIT LE COMMIT, PAS LE REPERTOIRE DE TRAVAIL : --essai passe par
`git archive HEAD`. Une modification non commitee n'est PAS mesuree, et le
script ne peut pas s'en apercevoir. Commiter d'abord (c'est deja la regle de
portee des sauvegardes de mutation de ce projet).

ANGLES MORTS, a connaitre AVANT de croire une sortie vide :
  - LES VIRTUELLES. Une methode virtuelle est referencee par la vtable meme
    si personne ne l'appelle : les cinq virtuelles de HostObject (orpheline
    n° 4 du §15.1, la plus grosse du jalon) sont HORS DE PORTEE de cet
    outil. Leur filet est l'oracle O5, pas celui-ci, et le §15.3 de la spec
    du jalon 2 l'ecrit deja.
  - TOUT CE DONT ON PREND L'ADRESSE : une fonction rangee dans un
    std::function, une table de pointeurs, un callback -- atteinte du point
    de vue du lieur, jamais appelee du point de vue du programme.
  - `[[gnu::used]]`, `__attribute__((retain))`, les constructeurs globaux.
  - LTO : les sections disparaissent avant la passe de gc et la sortie
    devient muette. Ce script NE PASSE PAS -flto, et ne doit pas.
  - L'INLINING D'UNE FONCTION DEFINIE DANS UN .cpp -- L'ANGLE MORT LE PLUS
    COUTEUX, ET IL A ETE PROUVE QUATRE FOIS AVANT D'ETRE ECRIT ICI (taches 2,
    9 et 12 du jalon 2). Une fonction qui a un appelant de production BIEN
    VIVANT, dans la MEME unite de traduction, peut n'avoir aucune section a
    elle : le compilateur l'a inlinee partout, la section d'origine reste
    vide, et --gc-sections la jette. Elle ressort alors ici, indiscernable
    d'une vraie orpheline. Mesure du 1er septembre 2026, sur 29 lignes de
    sortie : SEPT etaient de cette nature -- Document::head() (appelee par
    Document::title(), meme .cpp), HtmlPage::next_slice(),
    Tokenizer::attr_value(), Tokenizer::in_attribute_return_state(),
    TreeBuilder::current(), TreeBuilder::switch_to(),
    ReadingModeBuilder::push_deco(). SOIT PRESQUE UN QUART.
    ⚠️ LE TRI SE FAIT A LA MAIN, ET DANS CE SENS-LA : pour chaque ligne,
    chercher un appelant dans src/ ; s'il en existe un et qu'il est lui-meme
    atteignable, c'est un artefact d'inlining, PAS une orpheline. Un
    inventaire qui prendrait la sortie brute pour une liste d'orphelines
    serait un constat sourcE et faux -- ce depot en a deja produit un.
  - LES FONCTIONS EN LIGNE ET LES TEMPLATES. Definies dans un en-tete, elles
    atterrissent dans une section COMDAT (`.text.NOM[NOM]`) ou ne sont pas
    emises du tout. Le filtre les ecarte volontairement : ce ne sont pas des
    modules morts, et les compter noierait le signal. Ce que cet outil voit,
    ce sont les fonctions DEFINIES DANS UN .cpp. Corollaire a ne pas
    oublier : `PlainTextPage::layout_count_for_tests()` (page.hpp) et
    `Interrupt::polls_for_tests()` (interrupt.hpp) sont en ligne et
    n'ont aucun appelant de production -- cet outil ne les verra jamais.
  - LES DONNEES. Seules les sections `.text` sont lues ; une table constante
    que plus personne n'indexe ne ressort pas ici.
  - UN LIEUR QUI NE CONNAIT PAS --print-gc-sections (mold, lld selon les
    versions) se tait, et un silence a exactement la forme d'un succes.
    D'ou la garde « aucune ligne du tout -> rc=2 », soeur de la garde de
    racine vide de couches.py.
"""
import argparse
import io
import os
import re
import shutil
import subprocess
import sys

LIGNE = re.compile(r"removing unused section '([^']+)' in file '([^']+)'")

# GCC coupe les chemins froids dans des sections `.text.unlikely.NOM` : sans
# ce retrait, `unlikely._ZN5sshos3web12run_rendererEi` ne se demangle pas et
# ressort comme une SECONDE entree, mangle, a cote de la vraie. Mesure sur
# ce depot, pas suppose.
PREFIXES = ("unlikely.", "hot.", "startup.", "exit.")

# L'ANCRE DU RETRAIT CONNU. Interrupt::reset() est defini hors-ligne, n'est
# pas virtuel, personne n'en prend l'adresse, et tous ses sites d'appel de
# PRODUCTION vivent dans src/web/renderer/renderer.cpp.
#
# ATTENTION -- CE GARDE A DEJA MENTI, ET C'EST SA PROPRE FORME QUI L'A MIS EN
# ECHEC. Il s'ecrivait `ANCRE_LIGNE = "interrupt_->reset();"` avec
# `ANCRE_COMPTE = 2`, et annoncait « si le compte change, l'epreuve s'arrete
# et le DIT ». La tache 11 a ajoute un TROISIEME site, ecrit `in.reset();`
# dans start_load() : le compte de la CHAINE n'a pas bouge (toujours 2), le
# garde n'a rien dit, la mutation n'a retire que DEUX appelants sur trois, et
# `--essai` est devenu ROUGE a HEAD avec un message qui accusait l'OUTIL
# (« son seul appelant a ete retire -- faux negatif ») d'un defaut qu'il
# n'avait pas. Un garde qui surveille un TEXTE pendant qu'il annonce
# surveiller une PROPRIETE est la facon exacte dont balayage.py a menti deux
# fois -- et il a menti une troisieme fois ici.
#
# Le motif reconnait desormais LES DEUX formes d'appel, par le RECEVEUR, et
# la substitution garde le receveur vivant : retirer `in.reset();` tout court
# rendrait le parametre `Interrupt& in` inutilise, et -Werror=unused-parameter
# ferait echouer la COMPILATION du mutant -- l'epreuve rougirait alors pour
# une raison qui n'a rien a voir avec ce qu'elle mesure.
#
# ⚠️ CE MOTIF NE PEUT PAS PROUVER QU'IL LES ATTRAPE TOUS : un quatrieme
# appelant nomme autrement passerait au travers. Ce qui le RATTRAPE, c'est
# l'epreuve elle-meme -- un appelant survivant garde le symbole vivant et
# `vu_apres` devient faux. Le message de cet echec-la nomme donc l'ancre EN
# PREMIER, plus jamais l'outil.
ANCRE_FICHIER = "src/web/renderer/renderer.cpp"
ANCRE_MOTIF = re.compile(r"\b(interrupt_|in)(?:->|\.)reset\(\);")
ANCRE_COMPTE = 4
ANCRE_SYMBOLE = "sshos::web::Interrupt::reset()"


def _run(cmd, cwd=None, capture_stderr=False):
    p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, text=True)
    if p.returncode != 0:
        sys.stderr.write(p.stdout)
        sys.stderr.write(p.stderr)
        raise RuntimeError("echec de : %s" % " ".join(cmd))
    return p.stderr if capture_stderr else p.stdout


def _compilateur(build):
    """Le MEME compilateur que celui du build de cote, relu dans le cache --
    jamais un `c++` en dur : le relien manuel doit voir la meme
    bibliotheque standard que la compilation."""
    for l in io.open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8"):
        if l.startswith("CMAKE_CXX_COMPILER:"):
            return l.split("=", 1)[1].strip()
    raise RuntimeError("CMAKE_CXX_COMPILER absent du cache de %s" % build)


def _demangle(noms):
    if not noms:
        return {}
    out = subprocess.run(["c++filt"], input="\n".join(noms), text=True,
                         stdout=subprocess.PIPE).stdout.splitlines()
    return dict(zip(noms, out))


def _objets(build, cible):
    out = []
    for d in ("sshos_core.dir", "%s.dir" % cible):
        for r, _, fs in os.walk(os.path.join(build, "CMakeFiles", d)):
            for f in fs:
                if f.endswith(".o"):
                    out.append(os.path.join(r, f))
    return sorted(out)


def _definies(obj):
    """Les fonctions `sshos::` DEFINIES et EXTERNES de cet objet ('T' pour
    nm). Sert au seul verdict que balayage.py ne peut pas rendre : jetees ==
    definies, c'est-a-dire MODULE ENTIER NON ATTEINT."""
    nm = shutil.which("nm") or "nm"
    r = subprocess.run([nm, "--defined-only", obj], stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, text=True)
    # ⚠️ LE CODE DE RETOUR, SOEUR DE LA GARDE DU SILENCE : si `nm` echoue,
    # `definies` est vide et le verdict « MODULE ENTIER NON ATTEINT » ne peut
    # plus se declencher -- SILENCIEUSEMENT. Un outil qui ne peut pas mesurer
    # ne rend pas un resultat.
    if r.returncode != 0:
        raise RuntimeError("nm a echoue sur %s : %s" % (obj, r.stderr.strip()))
    txt = r.stdout
    bruts = [l.split()[2] for l in txt.splitlines()
             if len(l.split()) == 3 and l.split()[1] == "T"]
    d = _demangle(bruts)
    return {d[b] for b in bruts if d[b].startswith("sshos::")}


def analyse(racine, travail, cible):
    """Rend {chemin_objet_relatif_a_src: (jetees, definies)} pour src/web/.

    QUATRE TEMPS : configurer de cote, batir la cible, RELIER LES OBJETS A LA
    MAIN, lire ce que le lieur a jete. Le troisieme temps est le seul qui ne
    va pas de soi : CMake relie `termos` contre libsshos_core.a, et un membre
    d'archive dont aucun symbole n'est requis N'ENTRE PAS DANS LE LIEN --
    il ne produit donc aucune section jetee, aucune ligne, aucun signal. En
    passant les .o un a un, TOUT entre, et --gc-sections retire alors tout ce
    que main() n'atteint pas, fonction par fonction ET fichier par fichier.
    C'est ce detail-la, et lui seul, qui fait la difference entre cet outil
    et balayage.py."""
    build = os.path.join(travail, "build")
    shutil.rmtree(build, ignore_errors=True)
    _run(["cmake", "-S", racine, "-B", build, "-DCMAKE_BUILD_TYPE=Release",
          "-DCMAKE_CXX_FLAGS=-ffunction-sections -fdata-sections"])
    _run(["cmake", "--build", build, "--target", cible,
          "-j", str(os.cpu_count() or 1)])
    cxx = _compilateur(build)
    objs = _objets(build, cible)
    if not objs:
        raise RuntimeError("aucun objet sous %s/CMakeFiles" % build)
    err = _run([cxx, "-o", os.path.join(travail, cible + "-gc")] + objs +
               ["-Wl,--gc-sections", "-Wl,--print-gc-sections"],
               cwd=build, capture_stderr=True)

    lignes = LIGNE.findall(err)
    # ⚠️ LA GARDE DU SILENCE, SOEUR DE LA RACINE VIDE DE couches.py : un
    # lieur qui ignore --print-gc-sections rend zero ligne, ce qui a la
    # forme EXACTE d'un arbre parfaitement atteint. Sur ce depot, un lien
    # complet en produit plusieurs centaines (638 mesurees au commit
    # 92988fa, dont 81 sous src/web/) : zero n'est pas un resultat, c'est
    # une panne.
    if not lignes:
        raise RuntimeError(
            "l'editeur de liens n'a signale AUCUNE section jetee : "
            "--print-gc-sections n'est pas supporte, rien n'a ete mesure")

    par_obj = {}
    for section, obj in lignes:
        if "/src/web/" not in obj.replace(os.sep, "/"):
            continue
        # `.text` SEULEMENT, ET JAMAIS UNE COMDAT. Le lien jette aussi des
        # `.group`, des `.data.rel.local.DW.ref.__gxx_personality_v0` et des
        # `.text.NOM[NOM]` -- ces dernieres etant les fonctions en ligne et
        # les instanciations de gabarits, qui ne sont pas du code mort mais
        # du code qui n'avait pas a etre emis ici. Les compter noierait le
        # signal sous std::basic_string::_M_dispose.
        if not section.startswith(".text.") or "[" in section:
            continue
        sym = section[len(".text."):]
        for p in PREFIXES:
            if sym.startswith(p):
                sym = sym[len(p):]
                break   # un prefixe et un seul : `unlikely.hot.NOM` n'existe
                        # pas, et le depouiller deux fois inventerait un symbole
        par_obj.setdefault(os.path.abspath(os.path.join(build, obj)), set()).add(sym)

    resultat = {}
    for obj, syms in par_obj.items():
        d = _demangle(sorted(syms))
        # `sshos::` SEULEMENT : le reste est de la plomberie de la
        # bibliotheque standard emise dans nos objets (std::_Function_handler
        # d'une lambda locale, par exemple), jamais du code de ce projet.
        jetees = {d[s] for s in syms if d[s].startswith("sshos::")}
        if not jetees:
            continue
        rel = obj[obj.replace(os.sep, "/").index("/src/web/") + 1:]
        resultat[rel] = (sorted(jetees), _definies(obj))
    return resultat


def rapport(res):
    total = 0
    for rel in sorted(res):
        jetees, definies = res[rel]
        total += len(jetees)
        for j in jetees:
            print("JETEE : %s -- %s" % (j, rel))
        if definies and set(jetees) == definies:
            print("MODULE ENTIER NON ATTEINT : %s (%d/%d fonctions jetees)"
                  % (rel, len(jetees), len(definies)))
    print("=== %d fonction(s) de src/web/ jetee(s) par l'editeur de liens ===" % total)
    return total


def essai(racine, travail, cible):
    """L'EPREUVE, CONTRE UN RETRAIT CONNU. DEUX MESURES, PAS UNE : l'arbre
    TEMOIN ne doit PAS sortir l'ancre (elle y est appelee), l'arbre MUTANT
    doit la sortir (son seul appelant y a ete retire). Une epreuve qui n'a
    que sa moitie positive ne distingue pas un outil juste d'un outil qui
    crie sur tout -- et c'est le mode d'echec exact que le §15.2 du maitre
    reproche a balayage.py."""
    base = os.path.join(travail, "essai")
    shutil.rmtree(base, ignore_errors=True)
    temoin, mutant = os.path.join(base, "temoin"), os.path.join(base, "mutant")
    os.makedirs(temoin)
    tar = subprocess.run(["git", "-C", racine, "archive", "HEAD"],
                         stdout=subprocess.PIPE)
    subprocess.run(["tar", "x", "-C", temoin], input=tar.stdout, check=True)
    shutil.copytree(temoin, mutant)

    p = os.path.join(mutant, ANCRE_FICHIER)
    s = io.open(p, encoding="utf-8").read()
    n = len(ANCRE_MOTIF.findall(s))
    if n != ANCRE_COMPTE:
        print("ECHEC DE L'EPREUVE : l'ancre a bouge -- %d site(s) d'appel de "
              "Interrupt::reset() dans %s, %d attendu(s). L'ANCRE EST PERIMEE, "
              "PAS L'OUTIL : recompter les appelants, corriger ANCRE_COMPTE, "
              "et verifier que ANCRE_MOTIF les reconnait TOUS."
              % (n, ANCRE_FICHIER, ANCRE_COMPTE))
        return 1
    # `(void)<receveur>;` et non un commentaire : voir le paragraphe de
    # l'ancre -- retirer l'appel tout court rendrait `Interrupt& in` inutilise.
    io.open(p, "w", encoding="utf-8").write(
        ANCRE_MOTIF.sub(lambda m: "(void)%s;  /* RETRAIT CONNU (--essai) */"
                                  % m.group(1), s))

    avant = analyse(temoin, os.path.join(base, "t"), cible)
    apres = analyse(mutant, os.path.join(base, "m"), cible)
    vu_avant = any(ANCRE_SYMBOLE in j for j, _ in avant.values())
    vu_apres = any(ANCRE_SYMBOLE in j for j, _ in apres.values())
    if vu_avant:
        print("ECHEC DE L'EPREUVE : %s ressort de l'arbre TEMOIN, ou elle est "
              "pourtant appelee -- faux positif" % ANCRE_SYMBOLE)
        return 1
    if not vu_apres:
        print("ECHEC DE L'EPREUVE : %s ne ressort PAS de l'arbre MUTANT.\n"
              "  CAUSE LA PLUS PROBABLE, ET IL FAUT LA VERIFIER D'ABORD : un "
              "site d'appel que ANCRE_MOTIF n'a pas reconnu a SURVECU a la "
              "mutation, donc le symbole reste vivant et l'outil a raison de "
              "ne pas le signaler. Relire les appelants de Interrupt::reset() "
              "dans %s.\n"
              "  L'outil n'est en cause QUE si la mutation a bien retire TOUS "
              "les appelants." % (ANCRE_SYMBOLE, ANCRE_FICHIER))
        return 1
    print("ESSAI temoin  : %s absente, comme il se doit" % ANCRE_SYMBOLE)
    print("ESSAI mutant  : %s ressort, comme il se doit" % ANCRE_SYMBOLE)
    print("=== l'epreuve reussit : le retrait connu ressort, et lui seul ===")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--racine", default=".")
    ap.add_argument("--cible", default="termos",
                    help="JAMAIS termos_tests -- voir l'en-tete de ce fichier")
    ap.add_argument("--travail", default="/var/tmp/atteignabilite",
                    help="/var/tmp, JAMAIS /tmp (tmpfs de 2,7 Go)")
    ap.add_argument("--strict", action="store_true",
                    help="sort 1 si au moins une fonction de src/web/ est jetee")
    ap.add_argument("--essai", action="store_true",
                    help="eprouve l'outil contre un retrait connu, temoin compris")
    a = ap.parse_args()
    # /tmp EST UN TMPFS DE 2,7 Go, DEJA REMPLI UNE FOIS PAR UNE COMPILATION
    # D'ESSAI -- cmake avait alors annonce un compilateur casse. Le refus est
    # ici plutot que dans un commentaire : deux builds complets tiennent dans
    # ce script.
    if a.travail == "/tmp" or a.travail.startswith("/tmp/"):
        print("REFUS : /tmp est un tmpfs de 2,7 Go, deja rempli une fois par "
              "une compilation d'essai. Utiliser /var/tmp.")
        return 2
    os.makedirs(a.travail, exist_ok=True)
    try:
        if a.essai:
            return essai(os.path.abspath(a.racine), a.travail, a.cible)
        n = rapport(analyse(os.path.abspath(a.racine), a.travail, a.cible))
    except RuntimeError as e:
        print("RIEN N'A ETE MESURE : %s" % e)
        return 2
    return 1 if (a.strict and n) else 0


if __name__ == "__main__":
    sys.exit(main())
