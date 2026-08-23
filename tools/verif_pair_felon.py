#!/usr/bin/env python3
"""UN PAIR QUI ECRIT SANS FIN NE DOIT PAS GELER LE BUREAU (jalon 1, C1/I1).

LA SONDE BOUT-EN-BOUT QUE LE RULING F-R2 DEMANDAIT. Le defaut, mesure par la
revue finale : les deux boucles de lecture ecrites a la main -- le navigateur
face au moteur, le demon face au client -- ne consultaient jamais `failed()`
entre deux `read()`. `FrameReader::feed()` court-circuite EN SILENCE des
l'echec : les octets sont jetes, la boucle continue, et un pair qui ecrit
sans fin ne rend jamais EAGAIN. Le seul epoll du demon n'est alors plus
jamais consulte -- plus un terminal servi, plus une touche traitee, plus une
fenetre repeinte.

⚠️ POURQUOI CETTE SONDE PILOTE UN CLIENT FELON ET PAS UN MOTEUR FELON. Depuis
que le moteur se lance par l'INODE du demon (`engine_exe_path()`), aucun
mecanisme supporte ne permet de lui substituer un autre binaire -- c'est
precisement l'objet de ce correctif-la. Le pair FELON encore atteignable de
l'exterieur, c'est le client : la socket est ABSTRAITE, donc n'importe quel
processus du meme uid peut l'ouvrir, et `SO_PEERCRED` ne restreint pas plus
loin. C'est le meme code de lecture (`common/drain.hpp`) des deux cotes.

⚠️ CE QUI DISCRIMINE, C'EST LE PLUS LONG SILENCE, PAS LE TOTAL. Un bureau
vivant repeint son tableau de bord une fois par seconde ; un demon coince
dans sa boucle de lecture n'ecrit plus un octet. Le total, lui, rattrape son
retard des que le demon repart -- il ne dirait rien.

⚠️ ET DEUX LEVIERS SONT INDISPENSABLES, tous deux entre les mains du pair :
`SO_SNDBUF` pousse au maximum du systeme, et PLUSIEURS ecrivains partageant
le descripteur. Sans eux, le lecteur du demon devance toujours son ecrivain,
`read()` rend EAGAIN, la boucle sort par la porte legitime et LA SONDE NE
VOIT RIEN -- une premiere version de cette sonde, ecrite en Python avec un
seul ecrivain bloquant, etait VERTE SUR LE CODE CASSE. Voir
tools/pair_felon.cpp pour la mesure des deux regimes.

⚠️ LE DEMON GELE N'HONORE PAS SIGTERM : ses signaux passent par un signalfd
que seule la boucle epoll lit, et c'est elle qui ne tourne plus.
`sonde.kill_daemon()` ne suffit donc pas ICI, et c'est le seul endroit du
projet ou c'est vrai. Le nettoyage finit par un SIGKILL, TOUJOURS par
l'etiquette TERMOS_BOOT_ID -- jamais par un motif de ligne de commande qui
trouverait le bureau vivant de la machine.

⚠️ AVANT TOUTE CHOSE : le pid du bureau REEL, par le LANCEUR installe
(`~/.local/bin/termos --status`), jamais par le binaire nu qui ment
(« aucun demon » alors que le bureau tourne). Reverifie a la fin.
"""
import os
import re
import select
import signal
import subprocess
import sys
import time

_RACINE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _RACINE)
import sonde  # noqa: E402

# L'AUXILIAIRE HOSTILE, COMPILE A LA DEMANDE. Il vit sous tools/ avec la
# sonde, jamais sous src/ : CMake ne le voit pas, et il ne peut donc pas
# deriver de la sonde qui l'utilise.
SOURCE = os.path.join(_RACINE, "pair_felon.cpp")
BINAIRE = "/var/tmp/termos-pair-felon"   # /var/tmp, JAMAIS /tmp

ok_all = True


def check(label, cond, extra=""):
    global ok_all
    print("   %-58s %s%s" % (label, "OK" if cond else "ECHEC",
                             ("  -- " + extra) if extra else ""), flush=True)
    if not cond:
        ok_all = False
    return cond


def pid_du_bureau_installe():
    lanceur = os.path.expanduser("~/.local/bin/termos")
    if not os.path.exists(lanceur):
        return None
    r = subprocess.run([lanceur, "--status"], capture_output=True, text=True, timeout=10)
    m = re.search(r"pid (\d+)", r.stdout)
    return int(m.group(1)) if m else None


def construire():
    """Compile l'auxiliaire. Rend son chemin, ou None.

    ⚠️ NE REND JAMAIS UN VERDICT VERT SI ELLE ECHOUE : l'appelant sort 2, pas
    0. C'est la lecon du C1 de la tranche 5 -- un outil qui n'a rien mesure ne
    doit pas rendre le code de succes."""
    for cc in ("c++", "g++", "clang++"):
        try:
            r = subprocess.run([cc, "-std=c++20", "-O2", "-o", BINAIRE, SOURCE],
                               capture_output=True, text=True)
        except OSError:
            continue          # ce compilateur-la n'existe pas, on essaie le suivant
        if r.returncode == 0:
            return BINAIRE
        print(r.stderr[:2000], flush=True)
    return None


def octets_pendant(fd, secondes):
    """Tout ce que le demon ecrit vers ce client pendant `secondes`, ET LE PLUS
    LONG SILENCE. C'est le silence qui dit qu'il n'est pas revenu a son epoll ;
    le total, lui, rattrape son retard des qu'il repart."""
    t0 = time.time()
    total = 0
    dernier = t0
    pire = 0.0
    while time.time() - t0 < secondes:
        r, _, _ = select.select([fd], [], [], 0.05)
        if not r:
            continue
        try:
            total += len(os.read(fd, 65536))
        except OSError:
            break
        maintenant = time.time()
        if maintenant - dernier > pire:
            pire = maintenant - dernier
        dernier = maintenant
    if time.time() - dernier > pire:
        pire = time.time() - dernier
    return total, pire


def main():
    avant = pid_du_bureau_installe()
    print("== Bureau reel de la machine, AVANT la sonde : pid %s" % avant)

    felon = construire()
    if felon is None:
        print("\n=== SONDE NON EXECUTEE : aucun compilateur C++ n'a su batir %s ===" % SOURCE)
        print("    (rc=2, JAMAIS 0 : une sonde qui n'a rien mesure ne rend pas succes)")
        return 2
    print("== Auxiliaire hostile bati : %s" % felon)

    client_pid, fd = sonde.spawn()
    inondation = None
    try:
        sonde.suivre(fd, 1.5)
        d = sonde.daemon_pid()
        if not check("le demon de la sonde existe", d is not None):
            return 1
        # LA GARDE QUI NE DEPEND DE RIEN D'AUTRE : ce pid n'est pas celui du
        # bureau de l'utilisateur. sonde.demons() l'assure deja par
        # l'etiquette, mais quatre sondes de ce projet ont deja tue la session
        # de travail.
        if not check("ce n'est PAS le bureau reel de la machine", d != avant,
                     "pid de la sonde = %s" % d):
            return 1

        vu, _ = sonde.grid_has(fd, "termos", seconds=3.0)
        check("le bureau de la sonde est peint AVANT l'inondation", vu)

        print("\n== 1. La reference : ce meme bureau AU REPOS")
        repos, silence_repos = octets_pendant(fd, 4.0)
        print("   au repos : %d octets / 4 s, plus long silence %.2f s"
              % (repos, silence_repos))
        check("la reference est mesurable (le demon sert bien ce client)", repos > 0)

        print("\n== 2. Un pair du meme uid annonce 32 Mio puis ecrit sans fin")
        j0 = sonde.jiffies(d)
        inondation = subprocess.Popen([felon, sonde.BOOT, "11", "12"])
        # ⚠️ ON MESURE DES LA PREMIERE MILLISECONDE, ET SANS JAMAIS CESSER DE
        # LIRE LE PTY. Une premiere version dormait 0,7 s « le temps que le
        # tampon du decodeur se remplisse » : elle jetait precisement la
        # fenetre ou le gel commence, et laissait le PTY non draine pendant
        # ce temps -- ce qui change ce que le demon fait. Mesuree ainsi, elle
        # rendait 1,01 / 1,71 / 3,60 s de silence sur trois executions du
        # MEME code casse : une sonde a moitie aveugle, donc inutilisable.
        pendant, silence = octets_pendant(fd, 9.0)
        jiff = sonde.jiffies(d) - j0
        print("   sous inondation : %d octets / 9 s, plus long silence %.2f s"
              % (pendant, silence))
        print("   jiffies du demon sur ces 9 s : %d" % jiff)
        inondation.wait()
        inondation = None

        print("\n== 3. Le demon est revenu a son epoll PENDANT l'inondation")
        check("jamais une seconde de silence de plus qu'au repos",
              silence <= silence_repos + 1.0,
              "%.2f s contre %.2f s au repos" % (silence, silence_repos))
        # UN COEUR PLEIN VAUT 100 jiffies/s. Le seuil est a 30 % d'un coeur
        # sur toute la fenetre : un bureau qui sert un client au repos en
        # consomme moins de 5 %, un demon gele en consomme 100 %.
        check("le demon ne brule pas un coeur", jiff < 9.0 * 30,
              "%d jiffies sur 9 s" % jiff)

        print("\n== 4. Le bureau est intact")
        vu2, _ = sonde.grid_has(fd, "termos", seconds=4.0)
        check("le bureau de la sonde est toujours peint APRES", vu2)
        check("le demon de la sonde est toujours vivant", sonde.daemon_pid() == d)

    finally:
        if inondation is not None:
            try:
                inondation.kill()
                inondation.wait()
            except OSError:
                pass
        sonde.close(client_pid, fd)
        # LE DERNIER RECOURS, ET IL EST NECESSAIRE ICI (voir l'en-tete) :
        # un demon gele ne lit jamais son signalfd. TOUJOURS par l'etiquette.
        for p in sonde.demons():
            try:
                os.kill(p, signal.SIGKILL)
                print("   (SIGKILL de secours sur le demon de sonde %d)" % p)
            except OSError:
                pass

    apres = pid_du_bureau_installe()
    print("\n== Bureau reel de la machine, APRES la sonde : pid %s" % apres)
    check("le bureau reel de la machine est INTACT (meme pid qu'avant)",
          avant is not None and avant == apres)

    print("\n=== %s ===" % ("PAIR FELON SURVECU" if ok_all else "ECHEC"))
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
