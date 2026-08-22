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
"""
import fcntl
import os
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
    import re
    import subprocess

    def pid_du_bureau_installe():
        lanceur = os.path.expanduser("~/.local/bin/termos")
        if not os.path.exists(lanceur):
            return None
        r = subprocess.run([lanceur, "--status"], capture_output=True, text=True, timeout=10)
        m = re.search(r"pid (\d+)", r.stdout)
        return int(m.group(1)) if m else None

    avant = pid_du_bureau_installe()
    print("== Bureau reel de la machine, AVANT la sonde : pid %s" % avant)

    chemin_texte = "/var/tmp/t12_texte_plein.txt"
    texte_plein(chemin_texte)
    print("== Texte synthetique ecrit : %s (%d octets)" %
          (chemin_texte, os.path.getsize(chemin_texte)))

    client_a, fd_a = sonde.spawn(BOOT)
    resize_pty(fd_a, ROWS_TERME, COLS_TERME)
    daemon = None
    try:
        suivre_local(fd_a, 1.2)
        daemon = sonde.daemon_pid(BOOT)
        if daemon is None:
            print("!! aucun demon de sonde trouve -- abandon")
            return 1

        print("\n== Ouverture du Navigateur (clavier -- cet outil ne verifie pas le clic)")
        sonde.ouvrir(fd_a, "navig")   # utilise le FLUX de sonde.py, inspecte par personne ici
        vu, _ = grid_has_local(fd_a, "Navigateur", seconds=3.0)
        if not vu:
            print("!! la fenetre Navigateur n'est jamais apparue -- abandon")
            return 1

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
            return 1

        print("== Navigation vers le texte synthetique (Ctrl+L, URL, Entree)")
        os.write(fd_a, b"\x0c")   # Ctrl+L : ouvre la saisie EN PLACE
        suivre_local(fd_a, 0.4)
        os.write(fd_a, ("file://" + chemin_texte).encode())
        suivre_local(fd_a, 0.4)
        os.write(fd_a, b"\r")
        vu, _ = grid_has_local(fd_a, "navigateur", seconds=5.0)  # un mot du texte
        if not vu:
            print("!! le texte synthetique n'est jamais apparu -- abandon")
            return 1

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
        print("   contenu attendu present dans la grille rejouee ? %s" %
              ("moteur" in grille_b))

        print("\n== Un seul client desormais (B). On vide, puis un cran de molette")
        # Position dans la zone de contenu (client_rect commence à (1,1) en
        # plein écran, le contenu une rangée plus bas -- voir la géométrie
        # en tête de fichier). (50, 20) est loin de tout bord.
        read_raw_until_quiet(fd_b, quiet=0.2, maximum=1.0)  # vidange
        os.write(fd_b, ("\033[<65;%d;%dM" % (51, 21)).encode())  # roue, bas
        rafale_scroll = read_raw_until_quiet(fd_b, quiet=0.4, maximum=3.0)
        n_scroll = len(rafale_scroll)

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

        def rapporte(nom, n, cel):
            o_cel = n / cel if cel else float("nan")
            print("   %-32s %6d o/trame   %8d cellules   %6.3f o/cellule" %
                  (nom, n, cel, o_cel))

        print("\n=== RESULTATS (mesures sur le vrai chemin, pas simules) ===")
        rapporte("repeint complet (contenu seul)", n_repaint, cellules)
        rapporte("repeint complet (terminal entier)", n_repaint, cellules_terme)
        rapporte("defilement d'un cran de molette (3 rangees)", n_scroll, cellules)
        rapporte("une frappe dans la barre d'URL", n_frappe, cellules)

        ref = 1.63
        o_cel_repaint = n_repaint / cellules if cellules else float("nan")
        facteur = o_cel_repaint / ref if ref else float("nan")
        print("\n   Reference §11 (simulee) : %.2f o/cellule -- facteur mesure/reference : %.2fx"
              % (ref, facteur))
        if facteur > 2.0:
            print("   !!! ECART DE PLUS D'UN FACTEUR DEUX : DEFAUT, PAS UNE VARIATION.")
        else:
            print("   -- dans la marge attendue (facteur <= 2x).")

        fermer_client(client_b, fd_b)
    finally:
        sonde.kill_daemon(BOOT)

    apres = pid_du_bureau_installe()
    print("\n== Bureau reel de la machine, APRES la sonde : pid %s" % apres)
    ok = avant is not None and avant == apres
    print("   %s" % ("OK -- meme pid" if ok else "ECHEC -- LE BUREAU A CHANGE"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
