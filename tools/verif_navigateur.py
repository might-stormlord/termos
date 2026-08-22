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
    try:
        sonde.suivre(fd, 1.0)
        d = sonde.daemon_pid()
        if not check("le demon de la sonde existe", d is not None):
            return 1

        print("\n== 1. Clic DROIT sur le bureau vide -- ouvre le menu au curseur")
        # Un bureau fraîchement démarré n'a aucune fenêtre : n'importe quel
        # point du fond est vide. (10, 5) n'est ni le panneau (bord), ni le
        # texte d'aide central (écran par défaut 80x24).
        sonde.clic(fd, 10, 5, bouton=2)
        lignes = sonde.suivre(fd, 0.8)
        sonde.montre(lignes, "menu ouvert au clic droit")
        x_menu, y_menu = sonde.trouve(lignes, "Navigateur")
        if not check("l'entree « Navigateur » est visible dans le menu",
                     x_menu >= 0 and y_menu >= 0):
            return 1

        print("\n== 2. Clic GAUCHE sur l'entree -- AUCUNE touche n'est envoyee, jamais")
        sonde.clic(fd, x_menu, y_menu, bouton=0)
        lignes = sonde.suivre(fd, 1.5)
        sonde.montre(lignes, "apres le clic sur Navigateur")

        tx, ty = sonde.trouve(lignes, "Navigateur")
        check("une fenetre titree « Navigateur » est apparue", tx >= 0 and ty >= 0)

        print("\n== 3. file:///etc/os-release s'affiche, replie a la largeur")
        vu_url, texte = sonde.grid_has(fd, "file:///etc/os-release", seconds=4.0)
        lignes_url = texte.split("\n") if isinstance(texte, str) else []
        check("la barre d'URL porte file:///etc/os-release", vu_url)

        vu_contenu, texte2 = sonde.grid_has(fd, "PRETTY_NAME", seconds=4.0)
        lignes_contenu = texte2.split("\n") if isinstance(texte2, str) else []
        sonde.montre(lignes_contenu, "grille apres chargement du fichier")
        check("le contenu du fichier (PRETTY_NAME=...) est bien peint",
             vu_contenu)

        # REPLIÉE À LA LARGEUR : la ligne PRETTY_NAME de /etc/os-release fait
        # 30 caractères (« PRETTY_NAME="Ubuntu 26.04 LTS" »), largement sous
        # la largeur de contenu même d'une fenêtre en cascade par défaut --
        # donc elle doit apparaître EN UNE SEULE fois sur son URL, jamais
        # coupée en deux lignes par un repli prématuré.
        ligne_entiere = any("PRETTY_NAME=\"Ubuntu" in r for r in lignes_contenu)
        check("la ligne PRETTY_NAME apparait ENTIERE sur une rangee (repli correct)",
             ligne_entiere)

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
