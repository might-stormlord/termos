#!/usr/bin/env python3
"""LA COLONNE VERTÉBRALE DU NAVIGATEUR, en une seule sonde (tâche 12, §14.5
et §15.3 de la spec).

Ouvrir le Navigateur par un CLIC dans le menu -- PAS au clavier, c'est la
règle du projet (« la souris d'abord », contraintes globales de ce jalon) --
puis vérifier que le fichier local par défaut (file:///etc/os-release)
s'affiche vraiment, replié à la largeur de la fenêtre.

⚠️ JAMAIS DANS LE FLUX BRUT : une trame positionne le curseur (`\\033[l;cH`)
puis écrit ; elle n'a pas de retours à la ligne. Chercher un motif dans les
octets bruts ne trouve rien. On rejoue TOUJOURS via `sonde.screen()` (par
`sonde.grid_has()`, qui force en plus un repeint complet à chaque tour via
`\\x01r` -- c'est ce qui rend la lecture fidèle même si le protocole est
DIFFÉRENTIEL et que ce client est déjà attaché depuis le début : un `\\x01r`
remet à zéro ce que le Differ croit déjà connu de CETTE connexion, donc la
rafale qui suit redit tout, exactement comme le ferait un client neuf.

⚠️ AVANT TOUTE CHOSE : le pid du bureau RÉEL de la machine, par le LANCEUR
installé (~/.local/bin/termos --status), jamais par le binaire nu
(~/.local/libexec/termos --status ment : « aucun démon » même quand le
bureau tourne). Vérifié À LA FIN que ce même pid vit encore -- quatre
sondes de ce projet ont déjà tué la session de travail de l'utilisateur.
"""
import os
import re
import subprocess
import sys

_RACINE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _RACINE)
import sonde  # noqa: E402

ok_all = True


def check(label, cond, extra=""):
    global ok_all
    print("   %-58s %s%s" % (label, "OK" if cond else "ECHEC",
                             ("  -- " + extra) if extra and not cond else ""),
          flush=True)
    if not cond:
        ok_all = False
    return cond


def pid_du_bureau_installe():
    """Le pid du VRAI bureau de la machine, par le LANCEUR -- jamais par le
    binaire nu, qui ment (« aucun demon » alors que le bureau tourne)."""
    lanceur = os.path.expanduser("~/.local/bin/termos")
    if not os.path.exists(lanceur):
        return None
    r = subprocess.run([lanceur, "--status"], capture_output=True, text=True, timeout=10)
    m = re.search(r"pid (\d+)", r.stdout)
    return int(m.group(1)) if m else None


def main():
    avant = pid_du_bureau_installe()
    print("== Bureau reel de la machine, AVANT la sonde : pid %s" % avant)

    client_pid, fd = sonde.spawn()

    # TOUR DE CORRECTION 1 (revue, I4) : chaque abandon anticipe etait un
    # `return 1` DEPUIS L'INTERIEUR du `try` -- le `finally` s'executait
    # bien (fermeture du client), mais `main()` rendait la main AVANT le
    # code qui relit `pid_du_bureau_installe()` et compare, puisque ce code
    # vivait TEXTUELLEMENT APRES le bloc try/finally, jamais dans un chemin
    # que ces retours anticipes traversaient. La regle dure de l'en-tete --
    # « Verifie A LA FIN que ce meme pid vit encore » -- etait donc
    # abandonnee precisement quand quelque chose avait mal tourne, le seul
    # cas ou elle aurait pu servir. Corrige en deplacant le corps dans une
    # fonction imbriquee : un `return` depuis LA ne quitte que `corps()`,
    # jamais `main()`, qui atteint TOUJOURS la revarification finale.
    def corps():
        sonde.suivre(fd, 1.0)
        d = sonde.daemon_pid()
        if not check("le demon de la sonde existe", d is not None):
            return

        print("\n== 1. Clic DROIT sur le bureau vide -- ouvre le menu au curseur")
        # ⚠️ TOUR DE CORRECTION 1 (revue, C2) : « un bureau fraichement
        # demarre n'a aucune fenetre » etait FAUX -- Session::ensure_window()
        # (session.cpp:838) ouvre TOUJOURS un Terminal par defaut,
        # kDefaultRect = {2, 1, 44, 14} (wm/manager.cpp), donc les rangees
        # 1-14 et les colonnes 2-45 sont OCCUPEES par une vraie fenetre.
        # (10, 5) tombait dedans : Session::on_mouse() (session.cpp:890,
        # garde du clic droit a 1144)
        # ne route le clic droit vers menu_.open_at() QUE si
        # `wm_.hit(m.x, m.y) == nullptr` -- ce clic-la etait donc livre au
        # Terminal, AUCUN menu ne s'ouvrait, et sonde.trouve() retrouvait
        # « Navigateur » sur l'entree du PANNEAU en derniere rangee, une
        # coincidence de grille plutot qu'une preuve. (70, 5) est HORS de
        # ce rectangle (colonne 70 > 45) : le panneau des compteurs systeme
        # dessine LA (session.cpp:1518-1523, « le fond d'ecran porte le
        # moniteur ») n'est PAS une fenetre du gestionnaire -- wm_.hit()
        # y rend nullptr, donc un clic droit dessus ouvre bien le menu.
        sonde.clic(fd, 70, 5, bouton=2)
        lignes = sonde.suivre(fd, 0.8)
        sonde.montre(lignes, "menu ouvert au clic droit")

        # EXIGER QUE LE MENU SOIT REELLEMENT APPARU, pas juste que le mot
        # « Navigateur » se trouve QUELQUE PART dans la grille : Menu::draw()
        # (shell/menu.cpp) peint TOUJOURS une invite "> " suivie, sur la
        # rangee immediatement en dessous, d'une ligne de separation faite
        # de tirets pleins (`kChrome`, meme fichier) -- une signature que
        # rien d'autre sur ce bureau ne produit par coincidence.
        menu_ouvert = any(
            "> " in lignes[i] and "----" in lignes[i + 1]
            for i in range(len(lignes) - 1))
        if not check("un cadre de menu (invite « > » + separateur) est bien apparu",
                     menu_ouvert):
            return

        x_menu, y_menu = sonde.trouve(lignes, "Navigateur")
        # ET l'entree trouvee n'est pas celle du panneau (toujours sur la
        # DERNIERE rangee de la grille) : le menu, lui, s'ouvre au curseur,
        # donc jamais colle au bord tout en bas de l'ecran a cette position.
        if not check("l'entree « Navigateur » est visible dans le menu (pas le panneau)",
                     x_menu >= 0 and y_menu >= 0 and y_menu != len(lignes) - 1):
            return

        print("\n== 2. Clic GAUCHE sur l'entree -- AUCUNE touche n'est envoyee, jamais")
        sonde.clic(fd, x_menu, y_menu, bouton=0)
        lignes = sonde.suivre(fd, 1.5)
        sonde.montre(lignes, "apres le clic sur Navigateur")

        tx, ty = sonde.trouve(lignes, "Navigateur")
        check("une fenetre titree « Navigateur » est apparue", tx >= 0 and ty >= 0)

        print("\n== 3. file:///etc/os-release s'affiche, replie a la largeur")
        vu_url, _ = sonde.grid_has(fd, "file:///etc/os-release", seconds=4.0)
        check("la barre d'URL porte file:///etc/os-release", vu_url)

        vu_contenu, texte2 = sonde.grid_has(fd, "PRETTY_NAME", seconds=4.0)
        lignes_contenu = texte2.split("\n") if isinstance(texte2, str) else []
        sonde.montre(lignes_contenu, "grille apres chargement du fichier")
        check("le contenu du fichier (PRETTY_NAME=...) est bien peint",
             vu_contenu)

        # ⚠️ TOUR DE CORRECTION 1 (revue, M6) : LA VERSION D'AVANT VERIFIAIT
        # QU'UNE LIGNE COURTE N'ETAIT PAS COUPEE -- « PRETTY_NAME="Ubuntu
        # 26.04 LTS" » (30 caracteres) tient dans N'IMPORTE QUELLE largeur
        # de fenetre raisonnable, replie ou pas. Ca ne prouve JAMAIS qu'un
        # repli a eu lieu, seulement qu'aucun n'etait necessaire -- et
        # « Ubuntu » en dur echouait a tort sur toute autre distribution.
        # Le critere 2 dit « replie A LA LARGEUR » : il faut donc observer
        # une ligne assez LONGUE pour l'exiger. `BUG_REPORT_URL` est un
        # champ standard d'os-release (freedesktop.org), present sur
        # quasi toute distribution, et sa valeur (une URL complete) depasse
        # presque toujours la largeur de contenu d'une fenetre en cascade
        # par defaut (~40 colonnes) -- CE fait-la, contrairement au nom de
        # la distribution, ne depend pas de laquelle tourne ici.
        idx_bug = next((i for i, r in enumerate(lignes_contenu) if "BUG_REPORT_URL=" in r), -1)
        replie_reellement = False
        if idx_bug >= 0:
            apres_champ = lignes_contenu[idx_bug].split("BUG_REPORT_URL=", 1)[1]
            # DEUX guillemets, pas un : le premier est celui qui OUVRE la
            # valeur (juste apres le `=`, toujours present) -- compter
            # « un guillemet quelconque » comptait donc TOUJOURS vrai des
            # l'ouverture, avant meme que le repli ait eu la moindre chance
            # de couper quoi que ce soit (bug trouve en executant CE
            # correctif). La valeur tient ENTIERE sur cette rangee si son
            # guillemet FERMANT y est AUSSI visible (2 guillemets) ; si le
            # repli l'a coupee, un seul (l'ouvrant) y est encore.
            replie_reellement = apres_champ.rstrip().count('"') < 2
        check("BUG_REPORT_URL (une ligne longue) est bien COUPEE par le repli, "
             "preuve qu'un repli a vraiment lieu", idx_bug >= 0 and replie_reellement)

    try:
        corps()
    finally:
        sonde.close(client_pid, fd)

    apres = pid_du_bureau_installe()
    print("\n== Bureau reel de la machine, APRES la sonde : pid %s" % apres)
    check("le bureau reel de la machine est INTACT (meme pid qu'avant)",
         avant is not None and avant == apres)

    print("\n=== %s ===" % ("NAVIGATEUR OUVERT AU CLIC, COLONNE VERTEBRALE VERIFIEE"
                            if ok_all else "ECHEC"))
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
