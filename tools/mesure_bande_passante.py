#!/usr/bin/env python3
"""LA MESURE DE BANDE PASSANTE, sur le vrai bureau (tâche 12, §11 et §14.5 de
la spec).

Le §11 a MESURÉ en simulant Differ::frame + sgr_transition, hors de tout
processus réel : 1,63 o/cellule pour un repeint complet d'une page de texte
100x36. Ce chiffre-là ne se re-dérive pas -- il est cité dans docs/REPRISE-
NAVIGATEUR.md. Ce que CE script mesure, c'est la même grandeur mais SUR LE
VRAI CHEMIN : vrai démon, vraie session, vrai moteur web, vrai Differ. Un
écart d'un facteur deux au-dessus de 1,63 est un défaut, pas une variation.

⚠️ AVANT TOUTE CHOSE : le pid du bureau RÉEL de la machine, par le LANCEUR
installé (~/.local/bin/termos --status), jamais par le binaire nu. Vérifié À
LA FIN que ce même pid vit encore -- même discipline que tools/verif_moteur_
meurt.py : quatre sondes de ce projet ont déjà tué la session de travail de
l'utilisateur.

LA MÉTHODE, et pourquoi elle tient compte du protocole DIFFÉRENTIEL :

Ce démon n'accepte qu'UN SEUL CLIENT À LA FOIS (« la connexion la plus
récente remplace toujours toute connexion précédente », src/daemon/
daemon.cpp) -- mais la SESSION, elle, survit au client (mêmes fenêtres,
même moteur en vie). Se RECONNECTER est donc, du point de vue du démon,
« attacher un client neuf » : la nouvelle connexion ne connaît rien de
l'état précédent, et la session lui envoie donc un REPEINT COMPLET --
exactement ce que le brief demande de mesurer, et exactement ce qu'un
client déjà attaché NE recevrait PAS (il ne reçoit que les cellules
modifiées, cf l'avertissement du brief). Chercher un mot dans les octets
bruts ne marcherait de toute façon pas : une trame positionne le curseur,
elle n'a pas de retours à la ligne (voir sonde.screen()).

Séquence :
  1. Un client A ouvre le Navigateur, passe en PLEIN ÉCRAN (Ctrl+A f) à une
     taille de terminal choisie pour que WebApp::content_rect() vaille
     EXACTEMENT 100x36 -- le calcul est écrit ci-dessous, vérifié contre
     wm/window.cpp::client_rect() et WebApp::content_rect() -- PUIS navigue
     vers un fichier texte LOCAL synthétique, assez long pour remplir et
     déborder le viewport. Plein écran AVANT de naviguer, pas après : sinon
     la mise en page se ferait à la largeur étroite de la fenêtre en
     cascade par défaut, et se referait une seconde fois pour rien.
  2. Client A est fermé, un client B se RECONNECTE (même TERMOS_BOOT_ID,
     même démon) : la première rafale qu'il reçoit EST le repeint complet
     mesuré.
  3. Sur ce même client B, désormais réglé : un seul cran de molette
     (défilement -- voir la remarque sur le grain, plus bas), puis UNE
     frappe de caractère après qu'une première a déjà levé la sélection
     entière du texte pré-rempli de la barre d'URL (sans quoi la frappe
     mesurée serait « remplacer toute la sélection », pas « taper un
     caractère de plus »).

⚠️ LE GRAIN DU DÉFILEMENT N'EST PAS LA LIGNE. `kWheelScrollRows` (src/web/
renderer/renderer.cpp) vaut 3 : un cran de molette déplace trois rangées,
PgDn en déplace `rows` (une page entière). Il n'existe, au J1, AUCUNE
commande qui défile d'exactement une ligne. Ce script mesure donc le plus
PETIT défilement réellement disponible -- un cran de molette, trois
rangées -- et le dit, plutôt que de prétendre à une mesure qui n'existe pas.

⚠️ TOUR DE CORRECTION 1 (revue, I1) : LA RAFALE CAPTURÉE PEINT TOUT LE
TERMINAL, PAS SEULEMENT LE CONTENU -- cadre de fenêtre, barre d'URL, ligne
d'état, panneau, compteurs système. Le §11 définit sa référence de
1,63 o/cellule sur une page de texte 100×36, CHROME EXCLU : diviser la
rafale entière par 3 600 cellules de contenu comparait deux grandeurs
différentes (mesuré 2,125 o/cellule, 1,30× -- FAUX). `bytes_par_rangee()`
impute chaque octet à la rangée que le dernier `CUP` a fixée (même méthode
que la revue), et seules les rangées `CONTENT_ROW_MIN..CONTENT_ROW_MAX`
comptent pour le numérateur "contenu seul" qui se compare au §11.
"""
import fcntl
import os
import re
import select
import struct
import sys
import termios
import time

_RACINE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _RACINE)
import sonde  # noqa: E402

BOOT = "sonde_bande_passante"

# ---------------------------------------------------------------------------
# La géométrie. content_rect() = client_rect(frame) moins 1 rangée en haut
# (barre d'URL) et 1 en bas (ligne d'état, tant qu'aucune bande d'erreur
# n'est affichée -- voir WebApp::content_rect(), browser.cpp).
# client_rect(frame) = {frame.w - 2, frame.h - 2} (wm/window.cpp).
# En plein écran, frame == tout le terminal (wm/layout.cpp:
# display_rect_for(Fullscreen) rend {0, 0, cols, rows}).
# Donc : cols_terme - 2 == CONTENT_W, rows_terme - 2 - 2 == CONTENT_H.
CONTENT_W = 100
CONTENT_H = 36
COLS_TERME = CONTENT_W + 2       # 102
ROWS_TERME = CONTENT_H + 4       # 40

# Les rangées de CONTENU en coordonnées CUP (1-indexées, comme les
# séquences `\033[<row>;<col>H` elles-mêmes -- voir cup(), src/render/
# diff.cpp:8, TOUJOURS row puis col, TOUJOURS les deux présents). Rangée 1 =
# barre de titre du cadre, rangée 2 = barre d'URL, rangées 3..38 = les 36
# rangées de CONTENT_H, rangée 39 = ligne d'état, rangée 40 = bord bas.
CONTENT_ROW_MIN = 3
CONTENT_ROW_MAX = CONTENT_ROW_MIN + CONTENT_H - 1   # 38

# TOUR DE CORRECTION 1 (revue, I1) : la CSI ne matche QUE `\033[...<lettre>`
# à l'origine ; les séquences DEC privées envoyées à l'attache d'un client
# neuf (`\033[?1002h`, `\033[?25l`...) portent un `?` avant les chiffres, que
# l'ancienne version de ce motif n'aurait pas reconnu -- élargi ici.
_CSI_RE = re.compile(rb'\x1b\[([0-9;?]*)([@-~])')


def bytes_par_rangee(rafale):
    """Attribue CHAQUE octet de la rafale à la rangée (CUP, 1-indexée) que
    le DERNIER `CUP` absolu (final `H` ou `f`) a fixée -- MÊME MÉTHODE que
    celle de la revue pour I1 : un CUP positionne le curseur, donc tout ce
    qui suit -- SGR compris, jusqu'au CUP suivant -- est le coût RÉEL de
    peindre CETTE rangée-là. Le CUP lui-même est compté dans la rangée
    qu'il vise, pas celle qu'il quitte : c'est lui qui rend l'écriture qui
    suit possible à cet endroit précis.

    Une séquence DEC privée envoyée AVANT le tout premier CUP (l'attache
    d'un client neuf) tombe donc, par construction, dans la rangée par
    défaut (1) -- jamais dans le CONTENU (3..38) : ce n'est déjà plus une
    approximation à corriger séparément, c'est une conséquence directe de
    la méthode.

    Rend {rangée: octets}, TOUJOURS en 1-indexé -- comparer directement à
    CONTENT_ROW_MIN/MAX, jamais à une rangée 0-indexée."""
    par_rangee = {}
    row = 1
    pos = 0
    for m in _CSI_RE.finditer(rafale):
        start, end = m.span()
        if start > pos:
            par_rangee[row] = par_rangee.get(row, 0) + (start - pos)
        params, final = m.group(1), m.group(2)
        if final in (b"H", b"f"):
            morceaux = params.split(b";")
            try:
                row = int(morceaux[0]) if morceaux and morceaux[0] else 1
            except ValueError:
                pass   # parametre non numerique (improbable) : rangee inchangee
        par_rangee[row] = par_rangee.get(row, 0) + (end - start)
        pos = end
    if pos < len(rafale):
        par_rangee[row] = par_rangee.get(row, 0) + (len(rafale) - pos)
    return par_rangee


def resize_pty(fd, rows, cols):
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))


# ⚠️ sonde.suivre()/sonde.grid_has() REJOUENT TOUJOURS EN 80x24 (screen() est
# appelé SANS argument par les deux). Notre terminal fait 102x40 : tout ce
# qui tombe hors de 80 colonnes ou 24 rangées serait SILENCIEUSEMENT absent
# de leur grille. On rejoue donc nous-mêmes, à la VRAIE taille, dans un flux
# accumulé local -- jamais le FLUX partagé de sonde.py, qu'on ne touche pas.
_FLUX_LOCAL = [""]


def suivre_local(fd, secondes):
    t, _ = sonde.read_for(fd, secondes)
    _FLUX_LOCAL[0] += t
    return sonde.screen(_FLUX_LOCAL[0], cols=COLS_TERME, rows=ROWS_TERME)


def grid_has_local(fd, needle, seconds=3.0):
    t0 = time.time()
    seen = ""
    while time.time() - t0 < seconds:
        os.write(fd, b"\x01r")
        txt, _ = sonde.read_for(fd, 0.7)
        _FLUX_LOCAL[0] += txt
        seen = "\n".join(sonde.screen(_FLUX_LOCAL[0], cols=COLS_TERME, rows=ROWS_TERME))
        if needle in seen:
            return True, seen
    return False, seen


def read_raw_until_quiet(fd, quiet=0.35, maximum=6.0):
    """Capture les OCTETS BRUTS (jamais décodés) depuis l'appel jusqu'à ce
    que plus rien n'arrive pendant `quiet` secondes. C'est ce compte-là, pas
    une longueur de chaîne décodée, qui est « la bande passante »."""
    buf = b""
    t0 = time.time()
    last = t0
    while True:
        r, _, _ = select.select([fd], [], [], 0.05)
        now = time.time()
        if r:
            try:
                c = os.read(fd, 1 << 20)
            except OSError:
                break
            if not c:
                break
            buf += c
            last = now
        if now - last > quiet:
            break
        if now - t0 > maximum:
            break
    return buf


def texte_plein(chemin, paragraphes=48, largeur_visee=280):
    """Un texte ASCII déterministe (xorshift64*, jamais rand() ni l'horloge --
    même discipline que les fuzzers de la suite), assez long pour déborder
    un viewport de 36 rangées UNE FOIS REPLIÉ à 100 colonnes. Des MOTS réels
    -- pas un caractère répété -- pour ne pas mesurer un cas dégénéré que
    sgr_transition rendrait artificiellement bon marché."""
    mots = ("le navigateur tisse une page de texte plein sans images ni "
            "reseau tandis que le moteur replie chaque ligne a la largeur "
            "du viewport fourni par le chrome qui possede la barre et la "
            "ligne d etat seule la zone de contenu traverse le fil sous "
            "forme d une grille complete jamais d un differentiel car le "
            "demon possede deja le seul diffeur du projet et un second "
            "etage serait un etat de plus a garder synchronise de part et "
            "d autre d une frontiere faillible").split()
    etat = [0x2545F4914F6CDD1D]

    def xs():
        x = etat[0]
        x ^= (x << 13) & 0xFFFFFFFFFFFFFFFF
        x ^= (x >> 7)
        x ^= (x << 17) & 0xFFFFFFFFFFFFFFFF
        etat[0] = x & 0xFFFFFFFFFFFFFFFF
        return etat[0]

    lignes = []
    for _ in range(paragraphes):
        ligne = ""
        while len(ligne) < largeur_visee:
            mot = mots[xs() % len(mots)]
            ligne = (ligne + " " + mot) if ligne else mot
        lignes.append(ligne)
    with open(chemin, "w", encoding="ascii") as fh:
        fh.write("\n".join(lignes) + "\n")


def lignes_synthetiques(paragraphes=48, largeur_visee=280):
    """LE TEXTE, SANS LE FICHIER -- extrait de `texte_plein()` (tâche 12) pour
    que les DEUX fixtures de `--page` portent LE MÊME TEXTE, mot pour mot.
    C'est la SEULE raison pour laquelle leur rapport veut dire quelque chose :
    deux documents différents mesurés au même endroit ne mesurent rien."""
    mots = ("le navigateur tisse une page de texte plein sans images ni "
            "reseau tandis que le moteur replie chaque ligne a la largeur "
            "du viewport fourni par le chrome qui possede la barre et la "
            "ligne d etat seule la zone de contenu traverse le fil sous "
            "forme d une grille complete jamais d un differentiel car le "
            "demon possede deja le seul diffeur du projet et un second "
            "etage serait un etat de plus a garder synchronise de part et "
            "d autre d une frontiere faillible").split()
    etat = [0x2545F4914F6CDD1D]

    def xs():
        x = etat[0]
        x ^= (x << 13) & 0xFFFFFFFFFFFFFFFF
        x ^= (x >> 7)
        x ^= (x << 17) & 0xFFFFFFFFFFFFFFFF
        etat[0] = x & 0xFFFFFFFFFFFFFFFF
        return etat[0]

    lignes = []
    for _ in range(paragraphes):
        ligne = ""
        while len(ligne) < largeur_visee:
            mot = mots[xs() % len(mots)]
            ligne = (ligne + " " + mot) if ligne else mot
        lignes.append(ligne)
    return lignes


def fabrique_les_deux_fixtures(base="/var/tmp/termos_j2_mesure"):
    """`base`.txt et `base`.html, MÊME TEXTE, deux types MIME -- c'est
    `guess_mime_from_extension()` (loader.cpp) qui décide, donc l'extension
    EST le branchement de `make_page()` et le `.html` passe par le vrai
    tokeniseur, le vrai arbre et le vrai mode lecture.

    ⚠️ LE BALISAGE N'AJOUTE AUCUN MOT. Les paragraphes sont les MÊMES lignes,
    enveloppées de `<p>` ; le `<h1>`, le `<ul>` et le `<blockquote>` reprennent
    des lignes déjà présentes. Ce que le rapport des deux mesure est donc le
    COÛT DU MODE LECTURE (puce, filet de citation, gras, retraits, rangées
    d'interligne), jamais la différence entre deux documents."""
    lignes = lignes_synthetiques()
    with open(base + ".txt", "w", encoding="ascii") as fh:
        fh.write("\n".join(lignes) + "\n")
    corps = ["<h1>" + lignes[0] + "</h1>"]
    corps.append("<ul>")
    for l in lignes[1:4]:
        corps.append("<li>" + l + "</li>")
    corps.append("</ul>")
    corps.append("<blockquote>" + lignes[4] + "</blockquote>")
    for l in lignes[5:]:
        corps.append("<p>" + l + "</p>")
    with open(base + ".html", "w", encoding="ascii") as fh:
        fh.write("<html><head><title>mesure</title></head><body>\n"
                 + "\n".join(corps) + "\n</body></html>\n")
    return base + ".txt", base + ".html"


def nouveau_client(boot, rows, cols):
    """Un client de PLUS attaché au MÊME démon -- jamais sonde.spawn(), qui
    tuerait le démon existant. Même technique que spawn(), sans le
    kill_daemon() initial : le démon n'accepte qu'une connexion à la fois,
    donc cette connexion REMPLACE la précédente (daemon.cpp), et la SESSION
    -- fenêtres et moteur compris -- lui survit intacte."""
    import pty
    pid, fd = pty.fork()
    if pid == 0:
        os.environ["TERM"] = "xterm-256color"
        os.environ["COLORTERM"] = "truecolor"
        os.environ["TERMOS_BOOT_ID"] = boot
        os.execv(sonde.BIN, [sonde.BIN])
        os._exit(1)
    resize_pty(fd, rows, cols)
    return pid, fd


def fermer_client(pid, fd):
    try:
        os.kill(pid, 9)
        os.waitpid(pid, 0)
    except OSError:
        pass
    try:
        os.close(fd)
    except OSError:
        pass


def main():
    import argparse
    import re
    import subprocess

    ap = argparse.ArgumentParser(description="mesure de bande passante, sur le vrai bureau")
    ap.add_argument("--page", default=None,
                    help="mesurer CE fichier local au lieu du texte synthetique -- "
                         "le MEME chemin de code, la MEME geometrie, la MEME imputation ; "
                         "c'est la seule facon de comparer deux fixtures entre elles")
    ap.add_argument("--fabrique-j2", action="store_true",
                    help="ecrit /var/tmp/termos_j2_mesure.{txt,html} -- MEME TEXTE, deux "
                         "types MIME -- puis sort sans rien mesurer")
    ap.add_argument("--motif", default="navigateur",
                    help="le mot cherche DANS LA GRILLE REJOUEE pour prouver que la page "
                         "est reellement peinte (jamais dans le flux brut)")
    args = ap.parse_args()

    if args.fabrique_j2:
        t, h = fabrique_les_deux_fixtures()
        print("fixtures ecrites :\n  %s (%d o)\n  %s (%d o)"
              % (t, os.path.getsize(t), h, os.path.getsize(h)))
        return 0

    def pid_du_bureau_installe():
        lanceur = os.path.expanduser("~/.local/bin/termos")
        if not os.path.exists(lanceur):
            return None
        r = subprocess.run([lanceur, "--status"], capture_output=True, text=True, timeout=10)
        m = re.search(r"pid (\d+)", r.stdout)
        return int(m.group(1)) if m else None

    avant = pid_du_bureau_installe()
    print("== Bureau reel de la machine, AVANT la sonde : pid %s" % avant)

    if args.page:
        chemin_texte = args.page
        if not os.path.exists(chemin_texte):
            print("!! %s n'existe pas -- abandon" % chemin_texte)
            return 1
        print("== Page mesuree (--page) : %s (%d octets)" %
              (chemin_texte, os.path.getsize(chemin_texte)))
    else:
        chemin_texte = "/var/tmp/t12_texte_plein.txt"
        texte_plein(chemin_texte)
        print("== Texte synthetique ecrit : %s (%d octets)" %
              (chemin_texte, os.path.getsize(chemin_texte)))

    client_a, fd_a = sonde.spawn(BOOT)
    resize_pty(fd_a, ROWS_TERME, COLS_TERME)

    # TOUR DE CORRECTION 1 (revue, I4) : voir verif_navigateur.py pour le
    # diagnostic complet -- un `return 1` depuis L'INTERIEUR du `try`
    # sautait la revarification finale du pid, textuellement APRES le
    # try/finally. Corrige de la meme facon : le corps vit dans une
    # fonction imbriquee, un `return` depuis la ne quitte que `corps()`.
    #
    # TOUR DE CORRECTION 2 (re-revue, ND-1) : CE `corps()` N'A PAS DE
    # `ok_all` COMME LES DEUX AUTRES SONDES -- le correctif ci-dessus a
    # donc transforme chaque `return` d'abandon en un SUCCES, puisque
    # `main()` ne regardait QUE le pid pour decider de son code de sortie.
    # Un simple drapeau supplementaire se serait rappele a l'oubli
    # exactement comme celui-ci : la garde qui ne peut pas etre oubliee
    # est structurelle. `corps()` REND DESORMAIS SES MESURES, jamais un
    # simple `True`/`False` -- tout `return` nu (chaque abandon ci-dessous)
    # est donc un `None` PAR CONSTRUCTION, sans qu'aucune ligne neuve n'ait
    # a s'en souvenir. Le succes exige d'ATTEINDRE la toute derniere ligne
    # de `corps()` ET d'y rendre le dictionnaire des trois mesures.
    def corps():
        suivre_local(fd_a, 1.2)
        daemon = sonde.daemon_pid(BOOT)
        if daemon is None:
            print("!! aucun demon de sonde trouve -- abandon")
            return None

        print("\n== Ouverture du Navigateur (clavier -- cet outil ne verifie pas le clic)")
        sonde.ouvrir(fd_a, "navig")   # utilise le FLUX de sonde.py, inspecte par personne ici
        vu, _ = grid_has_local(fd_a, "Navigateur", seconds=3.0)
        if not vu:
            print("!! la fenetre Navigateur n'est jamais apparue -- abandon")
            return None

        # PLEIN ÉCRAN AVANT DE NAVIGUER, PAS APRÈS : sinon la première mise
        # en page se ferait à la largeur ÉTROITE de la fenêtre en cascade
        # par défaut (kDefaultRect, 44x14), et un mot recherché pourrait
        # tomber juste après le bord de CETTE largeur-là -- rencontré pour
        # de vrai en écrivant cette sonde. Aller au plein écran D'ABORD
        # rend la recherche qui suit fidèle à la géométrie qu'on va mesurer.
        print("== Plein ecran (Ctrl+A f), pour un viewport de %dx%d colonnes x rangees"
              % (COLS_TERME, ROWS_TERME))
        os.write(fd_a, b"\x01f")
        time.sleep(1.5)
        lignes = suivre_local(fd_a, 1.0)

        # VÉRIFICATION DE GÉOMÉTRIE, PAS UNE HYPOTHÈSE : si le coin bas-droit
        # du terminal ENTIER porte un glyphe de cadre (la poignée de
        # redimensionnement, wm/decor.cpp), la fenêtre plein écran occupe
        # bien tout le terminal -- donc content_rect() vaut bien 100x36.
        coin = lignes[ROWS_TERME - 1][COLS_TERME - 1]
        print("   coin bas-droit du terminal (attendu : un glyphe de cadre, pas une espace) : %r"
              % coin)
        if coin == " ":
            print("!! LA GEOMETRIE ATTENDUE N'EST PAS CONFIRMEE -- la mesure qui suit ne")
            print("   porterait pas sur 100x36 cellules de contenu. Abandon plutot que de")
            print("   rapporter un o/cellule calcule sur une hypothese fausse.")
            return None

        print("== Navigation vers le texte synthetique (Ctrl+L, URL, Entree)")
        os.write(fd_a, b"\x0c")   # Ctrl+L : ouvre la saisie EN PLACE
        suivre_local(fd_a, 0.4)
        os.write(fd_a, ("file://" + chemin_texte).encode())
        suivre_local(fd_a, 0.4)
        os.write(fd_a, b"\r")
        vu, _ = grid_has_local(fd_a, args.motif, seconds=5.0)  # un mot du texte
        if not vu:
            print("!! le texte synthetique n'est jamais apparu -- abandon")
            return None

        print("\n== Fermeture du client A, reconnexion d'un client B (meme demon)")
        fermer_client(client_a, fd_a)
        time.sleep(0.3)
        client_b, fd_b = nouveau_client(BOOT, ROWS_TERME, COLS_TERME)

        print("== Capture du repeint complet (premiere rafale du client neuf)")
        rafale = read_raw_until_quiet(fd_b, quiet=0.5, maximum=8.0)
        n_repaint = len(rafale)
        cellules = CONTENT_W * CONTENT_H
        cellules_terme = COLS_TERME * ROWS_TERME
        # REJOUÉ EN GRILLE (pas une recherche dans les octets bruts, §
        # avertissement du brief) : cette rafale EST à elle seule un repeint
        # complet, donc la rejouer seule suffit à y retrouver le contenu.
        grille_b = "\n".join(sonde.screen(rafale.decode("utf-8", "replace"),
                                          cols=COLS_TERME, rows=ROWS_TERME))
        # TOUR DE CORRECTION 1 (revue, M10) : ceci etait un simple `print`,
        # jamais une garde -- une page blanche (moteur mort avant d'avoir
        # rien peint, chargement qui echoue silencieusement...) aurait
        # rapporte un o/cellule et un rc=0 sans que rien ne le signale.
        contenu_present = args.motif in grille_b
        print("   contenu attendu present dans la grille rejouee ? %s" % contenu_present)
        if not contenu_present:
            print("!! LA GRILLE REJOUEE NE CONTIENT PAS LE TEXTE ATTENDU -- abandon plutot")
            print("   que de rapporter un o/cellule calcule sur une page vide ou fausse.")
            return None

        print("\n== Un seul client desormais (B). On vide, puis un cran de molette")
        # Position dans la zone de contenu (client_rect commence à (1,1) en
        # plein écran, le contenu une rangée plus bas -- voir la géométrie
        # en tête de fichier). (50, 20) est loin de tout bord.
        read_raw_until_quiet(fd_b, quiet=0.2, maximum=1.0)  # vidange
        os.write(fd_b, ("\033[<65;%d;%dM" % (51, 21)).encode())  # roue, bas
        rafale_scroll = read_raw_until_quiet(fd_b, quiet=0.4, maximum=3.0)
        n_scroll = len(rafale_scroll)
        # TOUR DE CORRECTION 1 (revue, M10) : une rafale a zero octet (la
        # roue n'aurait rien fait, ou le message SGR n'aurait pas ete
        # traite) passait avant en silence -- un o/cellule de zero ET un
        # rc=0, comme si le defilement avait ete mesure avec succes.
        if n_scroll == 0:
            print("!! LE CRAN DE MOLETTE N'A PRODUIT AUCUN OCTET -- abandon.")
            return None

        print("== Barre d'URL : un clic, PUIS deux frappes -- seule la SECONDE")
        print("   est mesuree (la premiere remplace la selection entiere)")
        # (29, 1) en 0-indexé absolu (rangée 1 = la barre d'URL, juste sous
        # la barre de titre du cadre ; colonne 29, dans le champ TEXTE --
        # voir UrlBar::layout(), les trois boutons tiennent les colonnes
        # 0 à 6). SGR est 1-indexé : +1 sur chaque coordonnée.
        os.write(fd_b, ("\033[<0;%d;%dM" % (30, 2)).encode())
        time.sleep(0.1)
        os.write(fd_b, ("\033[<0;%d;%dm" % (30, 2)).encode())
        read_raw_until_quiet(fd_b, quiet=0.3, maximum=1.5)  # vidange du clic
        os.write(fd_b, b"a")  # remplace toute la selection -- pas mesure
        read_raw_until_quiet(fd_b, quiet=0.3, maximum=1.5)
        os.write(fd_b, b"b")  # UNE frappe ordinaire -- mesuree
        rafale_frappe = read_raw_until_quiet(fd_b, quiet=0.4, maximum=3.0)
        n_frappe = len(rafale_frappe)
        if n_frappe == 0:
            print("!! LA FRAPPE N'A PRODUIT AUCUN OCTET -- abandon.")
            return None

        # TOUR DE CORRECTION 1 (revue, I1) : LE CHIFFRE DE TETE DIVISAIT UN
        # NUMERATEUR "TERMINAL ENTIER" PAR UN DENOMINATEUR "CONTENU SEUL"
        # (7649 o / 3600 cellules = 2,125, cite comme 1,30x la reference).
        # Ce n'etaient pas deux mesures d'une meme grandeur : la rafale
        # entiere peint aussi le cadre de fenetre, la barre d'URL, la ligne
        # d'etat, le panneau et les compteurs systeme -- pas seulement les
        # 3600 cellules de contenu. Corrige en imputant CHAQUE octet a sa
        # rangee (bytes_par_rangee(), meme methode que la revue) et en ne
        # sommant QUE les rangees de contenu (CONTENT_ROW_MIN..MAX) pour le
        # numerateur "contenu seul" -- le chiffre qui se compare au §11.
        def contenu_seul(rafale_brute):
            par_rangee = bytes_par_rangee(rafale_brute)
            return sum(o for r, o in par_rangee.items()
                      if CONTENT_ROW_MIN <= r <= CONTENT_ROW_MAX)

        n_repaint_contenu = contenu_seul(rafale)
        n_scroll_contenu = contenu_seul(rafale_scroll)
        n_frappe_contenu = contenu_seul(rafale_frappe)

        def rapporte(nom, n_contenu, n_terme, cel, cel_terme):
            o_cel = n_contenu / cel if cel else float("nan")
            o_cel_terme = n_terme / cel_terme if cel_terme else float("nan")
            print("   %-32s %6d o (contenu, %5d cel, %6.3f o/cel)   "
                  "%6d o (trame entiere, %6.3f o/cel)" %
                  (nom, n_contenu, cel, o_cel, n_terme, o_cel_terme))

        print("\n=== RESULTATS (mesures sur le vrai chemin, pas simules) ===")
        print("   octets imputes a une rangee HORS CONTENU (%d..%d exclues) NE COMPTENT PAS"
              % (CONTENT_ROW_MIN, CONTENT_ROW_MAX))
        rapporte("repeint complet", n_repaint_contenu, n_repaint, cellules, cellules_terme)
        rapporte("defilement d'un cran de molette (3 rangees)",
                 n_scroll_contenu, n_scroll, cellules, cellules_terme)
        rapporte("une frappe dans la barre d'URL",
                 n_frappe_contenu, n_frappe, cellules, cellules_terme)

        ref = 1.63
        o_cel_contenu = n_repaint_contenu / cellules if cellules else float("nan")
        facteur = o_cel_contenu / ref if ref else float("nan")
        print("\n   Reference §11 (simulee, CONTENU SEUL, 100x36) : %.2f o/cellule" % ref)
        print("   Mesure ici, CONTENU SEUL (rangees %d..%d imputees)  : %.3f o/cellule -- %.2fx"
              % (CONTENT_ROW_MIN, CONTENT_ROW_MAX, o_cel_contenu, facteur))
        if facteur > 2.0:
            print("   !!! ECART DE PLUS D'UN FACTEUR DEUX : DEFAUT, PAS UNE VARIATION.")
        else:
            print("   -- dans la marge attendue (facteur <= 2x).")

        fermer_client(client_b, fd_b)

        # SEUL CHEMIN QUI REND AUTRE CHOSE QUE None : atteindre CETTE ligne
        # exige d'avoir traverse tous les abandons ci-dessus sans en
        # declencher aucun -- les trois mesures existent forcement ici.
        return {"o_cel_repaint": o_cel_contenu, "o_cel_scroll": n_scroll_contenu / cellules,
               "o_cel_frappe": n_frappe_contenu / cellules, "facteur": facteur}

    resultat = None
    try:
        resultat = corps()
    finally:
        sonde.kill_daemon(BOOT)

    apres = pid_du_bureau_installe()
    print("\n== Bureau reel de la machine, APRES la sonde : pid %s" % apres)
    pid_ok = avant is not None and avant == apres
    print("   %s" % ("OK -- meme pid" if pid_ok else "ECHEC -- LE BUREAU A CHANGE"))

    # TOUR DE CORRECTION 2 (re-revue, ND-1) : `pid_ok` SEUL DECIDAIT DU CODE
    # DE SORTIE -- un abandon en cours de sonde (rien mesure) rendait donc
    # `rc=0` des lors que le bureau reel n'avait pas bouge, ce qui est
    # PRESQUE TOUJOURS vrai meme quand la sonde n'a rien prouve. La sonde
    # a mesure quelque chose SSI `resultat` n'est pas `None` -- impossible
    # a l'oublier, puisque c'est la seule facon dont `corps()` rend autre
    # chose que `None`.
    mesures_ok = resultat is not None
    if not mesures_ok:
        print("!! AUCUNE MESURE PRODUITE (abandon en cours de sonde) -- ECHEC, meme si le "
              "bureau reel est intact.")
    return 0 if (pid_ok and mesures_ok) else 1


if __name__ == "__main__":
    sys.exit(main())
