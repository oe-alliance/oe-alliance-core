SUMMARY = "tunerOS skin for OpenATV (Full HD, GLES)"
DESCRIPTION = "tunerOS 1.0: Full HD skin with companion plugin and the front display skin tunerOS-LCD. Dark and light, GLES and classic."
HOMEPAGE = "https://github.com/dvb-Man/tunerOS"
MAINTAINER = "DVB Man"

require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc

inherit gitpkgv allarch

SRC_URI = "git://github.com/dvb-Man/tunerOS.git;protocol=https;branch=main"
SRCREV = "${AUTOREV}"
PV = "1.0+git"
PKGV = "1.0+git${GITPKGV}"
# "1.0+git…" sorts above the manual packages "1.0-rNNN", so existing installations update in place.

S = "${UNPACKDIR}/${BP}"
RDEPENDS:${PN} = "enigma2"
RCONFLICTS:${PN} = "enigma2-plugin-skins-appletv-os-fhd"
RREPLACES:${PN} = "enigma2-plugin-skins-appletv-os-fhd"
FILES:${PN} = "${libdir} /usr/share"

do_install() {
    install -d ${D}${libdir} ${D}/usr/share
    cp -r --preserve=mode,links --no-preserve=ownership ${S}/src/usr/lib/* ${D}${libdir}/
    cp -r --preserve=mode,links --no-preserve=ownership ${S}/src/usr/share/* ${D}/usr/share/
    chmod -R a+rX ${D}/usr/share/enigma2/
}

# Package scripts are kept identical to packaging/CONTROL in the tunerOS repository (tools/sync_feed_recipe.py).
# postinst only makes sense on the receiver (checks and restores files under /usr/share/enigma2 and /etc/enigma2).
pkg_preinst:${PN}() {
# Sicherung vor Installation/Aktualisierung (keine Änderung an Systemdateien)
B=/etc/enigma2/tunerOS-backup
mkdir -p $B
# RC1 r97: kurze, einheitliche Ausgabe (Fehler und Warnungen bleiben sichtbar, Erfolg ohne Einzelmeldungen)
echo "tunerOS 1.0 (r130)"
if [ "$1" = "upgrade" ] || [ -f /usr/share/enigma2/tunerOS/VERSION ]; then echo "Updating tunerOS …"; echo upgrade > $B/.r97-mode; else echo "Installing tunerOS …"; echo install > $B/.r97-mode; fi
# 1.0 BETA 1: bei Aktualisierung von einer früheren Version Merker setzen – der bis r31 vorbelegte Ort bleibt dann
# erhalten (r32.py). Neuinstallationen haben keinen vorbelegten Ort.
if [ "$1" = "upgrade" ] || [ -f /usr/share/enigma2/tunerOS/VERSION ]; then echo "${2:-$(cat /usr/share/enigma2/tunerOS/VERSION 2>/dev/null)}" > $B/upgrade-r32; fi
[ -f /etc/enigma2/settings ] && cp /etc/enigma2/settings $B/settings-before-install-$(date +%Y%m%d-%H%M%S)
# Beta 14 r93 (Korrektur): War die erste r93-Fassung (Menü-Icons v6, Vorgabe Aurora) installiert und keine Icon-Farbe
# gespeichert, bleibt Aurora – Merker für postinst und das Plugin (einmalig). Sonst gilt die gespeicherte Wahl bzw. Spectrum.
if [ -d /usr/share/enigma2/tunerOS/menuicons/aurora ] && [ ! -d /usr/share/enigma2/tunerOS/menuicons/spectrum ] && ! grep -q '^config.plugins.tunerOS.iconColor=' /etc/enigma2/settings 2>/dev/null; then touch $B/iconcolor-aurora; fi
# vorhandene Theme-Wahl bei Aktualisierung merken
if [ -L /usr/share/enigma2/tunerOS/theme ]; then readlink /usr/share/enigma2/tunerOS/theme > $B/theme-before-update; fi
# Beta 6: keine Rückfallkopie "tunerOS-vorher" mehr. Sie erschien als eigener Skin in der Skin-Auswahl, belegte rund
# 23 MB Flash und war nach dem Entfernen von tunerOS ohne Plugin nicht lauffähig. Eine von früheren Versionen angelegte
# Kopie (nur dieser eine tunerOS-eigene Ordner) wird entfernt – außer sie ist gerade als Skin aktiv.
P=/usr/share/enigma2/tunerOS-vorher
if [ -d "$P" ] || [ -d "$P.neu" ]; then
	if grep -q '^config.skin.primary_skin=tunerOS-vorher/' /etc/enigma2/settings 2>/dev/null; then
		echo "Hinweis: 'tunerOS-vorher' ist als Skin aktiv und bleibt erhalten. Bitte 'tunerOS' wählen; danach wird die Kopie beim nächsten Update entfernt."
	else
		rm -rf "$P" "$P.neu"
	fi
fi
exit 0
}
pkg_postinst_ontarget:${PN}() {
S=/usr/share/enigma2/tunerOS
B=/etc/enigma2/tunerOS-backup
# Theme-Wahl nach Aktualisierung wiederherstellen
if [ -f $B/theme-before-update ]; then T=$(cat $B/theme-before-update); [ -d "$S/$T" ] && ln -sfn "$T" "$S/theme"; rm -f $B/theme-before-update; fi
[ -L "$S/theme" ] || ln -sfn themes/dark "$S/theme"
# Selbstprüfung: liegt wirklich die neue skin.xml auf der Box?
if ! grep -q "Version 1.0" "$S/skin.xml"; then echo "FEHLER: $S/skin.xml ist nicht Version 1.0 - Skin NICHT aktivieren!"; exit 1; fi
if grep -q 'value="center"' "$S/skin.xml"; then echo "FEHLER: alte skin.xml gefunden - Skin NICHT aktivieren!"; exit 1; fi
# r18: Plugin vollständig? (fehlende Datei = Fehler mit Rückgabecode 1, opkg meldet ihn)
P=/usr/lib/enigma2/python/Plugins/Extensions/tunerOS
for f in __init__.py i18n.py plugin.py core.py screens.py menukey.py radiotext.py design.py appicons.py quickmenu.py r24.py r25.py r28.py r32.py legaltext.py legaltext_en.py iconcolors.py menuicons10.py externalicons.py radiomode.py radiobar.py apps2.py beta4.py beta5.py warnview.py beta6.py beta11.py beta12.py horizon.py horizon_ui.py fontwidth_semibold25.json locale/tunerOS.pot locale/de/LC_MESSAGES/tunerOS.mo locale/en/LC_MESSAGES/tunerOS.mo; do
	[ -r "$P/$f" ] || { echo "FEHLER: $P/$f fehlt - Installation unvollständig" >&2; exit 1; }
done
for f in TunerOSTech.py TunerOSWarning.py TunerOSStreamInfo.py TunerOSListContext.py TunerOSSignal.py TunerOSMenuEntry.py TunerOSRadioInfo.py TunerOSTuners.py TunerOSBadge.py TunerOSPiconCaption.py TunerOSOption.py TunerOSPlayTime.py; do
	[ -r "/usr/lib/enigma2/python/Components/Converter/$f" ] || { echo "FEHLER: Converter $f fehlt" >&2; exit 1; }
done
for f in TunerOSImage.py TunerOSPicon.py TunerOSPiconName.py TunerOSKeyHint.py TunerOSTempBar.py TunerOSLcdPicon.py; do
	[ -r "/usr/lib/enigma2/python/Components/Renderer/$f" ] || { echo "FEHLER: Renderer $f fehlt" >&2; exit 1; }
done
# alte Python-Zwischendateien nur im eigenen Plugin-Ordner entfernen (keine fremden Ordner)
rm -rf "$P/__pycache__"
# BETA 4: Python-Zwischendateien geänderter Converter (nur tunerOS-eigene Dateien)
rm -f /usr/lib/enigma2/python/Components/Converter/__pycache__/TunerOS*.pyc /usr/lib/enigma2/python/Components/Renderer/__pycache__/TunerOS*.pyc
# r37: Kalender nicht mehr Bestandteil von tunerOS – Reste früherer Versionen (nur Programmdateien/Symbole, keine Termine)
rm -rf "$P/kalender" "$S/mainmenu/kalender" "$S/mainmenu/tuneros_kalender.png"
# RC1 r97: keine Statuszeilen bei Erfolg (Paketstand, gewählter Skin) – nur noch der Hinweis weiter unten, falls tunerOS
# nicht als Skin gewählt ist.
SK=$(grep '^config.skin.primary_skin=' /etc/enigma2/settings 2>/dev/null | cut -d= -f2)
grep -q 'TunerOSRadioInfobar' $S/skin_screens.xml || { echo "FEHLER: Radio-Bildschirm fehlt in $S/skin_screens.xml" >&2; exit 1; }
[ -r "$P/radiobar.py" ] || { echo "FEHLER: $P/radiobar.py fehlt" >&2; exit 1; }
# r31: Reste von r30 (radioscreen.py) entfernen, falls die Datei nicht von opkg gelöscht wurde
rm -f "$P/radioscreen.py"
grep -q 'name="text"' $S/skin_screens.xml || { echo "FEHLER: Console-Bildschirm unvollständig" >&2; exit 1; }
# r89: Modern Horizon und Farbgestaltung vorhanden? Beta 14: EMC-Infobar „Minimal“ und Menü-Icons 1.0 (4 Farbvarianten)
grep -q 'name="EMCMediaCenter_horizon"' $S/skin_plugins.xml || { echo "FEHLER: Modern Horizon fehlt in $S/skin_plugins.xml" >&2; exit 1; }
grep -q 'name="EMCMediaCenter_minimal"' $S/skin_plugins.xml || { echo "FEHLER: EMC-Infobar Minimal fehlt in $S/skin_plugins.xml" >&2; exit 1; }
grep -q 'name="TunerOSHorizonColors"' $S/skin_screens.xml || { echo "FEHLER: Farbgestaltung fehlt in $S/skin_screens.xml" >&2; exit 1; }
# je Farbe (Beta 14 r93, Designprofile Dark/Light/Graphite): 210 Originalgrößen + 5 × 180 Menülisten + 5 × 15 Konfigurationsmenü
# + 5 × 9 Startseite + 2 × 180 große Bilder (128 px) + 5 Frontdisplay = 1595 Dateien (1.0: beim Bau gezählt)
for c in spectrum white aurora carbon; do
	# RC1: gleiche Bilder sind Verweise (Paketgröße) – gezählt werden Dateien und Verweise; kein Verweis darf ins Leere zeigen
	MF=$(find $S/menuicons/$c -name '*.png' -type f | wc -l); ML=$(find $S/menuicons/$c -name '*.png' -type l | wc -l)
	[ $((MF + ML)) -eq 1595 ] || { echo "FEHLER: Menü-Icons $c unvollständig ($S/menuicons/$c: $MF Dateien, $ML Verweise)" >&2; exit 1; }
	for l in $(find $S/menuicons/$c -name '*.png' -type l); do [ -e "$l" ] || { echo "FEHLER: Verweis ohne Ziel: $l" >&2; exit 1; }; done
done
# mainmenu/ darf nur Verweise in menuicons/ enthalten – eine übrig gebliebene echte Datei (z. B. nach abgebrochener
# Installation) würde sonst unbemerkt ein altes Symbol zeigen.
MMF=$(find $S/mainmenu -type f | wc -l); MML=$(find $S/mainmenu -type l | wc -l)
if [ "$MMF" -ne 0 ] || [ "$MML" -ne 210 ]; then echo "FEHLER: $S/mainmenu enthält $MMF Dateien und $MML Verweise (erwartet: 0 und 210) – bitte Paket erneut installieren." >&2; exit 1; fi
# Beta 14: gespeicherte Icon-Farbe nach dem Update wiederherstellen (Verweise in $S/mainmenu; Vorgabe Spectrum, bei
# Merker von preinst Aurora). Gelingt
# das hier nicht, setzt das Plugin sie beim nächsten Start – die Meldung bleibt sichtbar.
# RC1 r97: Erfolgsmeldung („… Menü-Icons auf '<Farbe>' umgestellt“) nicht ausgeben; Warnungen bleiben sichtbar
ICO=$(python3 "$P/iconcolors.py" --apply 2>&1) || echo "HINWEIS: Icon-Farben werden beim nächsten Start der Oberfläche gesetzt."
printf '%s\n' "$ICO" | grep -v "Menü-Icons auf '.*' umgestellt$" | grep -v '^$'
# Beta 14: GlowIcons (Beta 12 r88 – Beta 13 r92) restlos entfernen. opkg löscht die Dateien des alten Pakets beim Update;
# übrig gebliebene werden hier nur entfernt, wenn sie byteweise den von tunerOS mitgelieferten entsprechen (SHA-256).
# Fremde Dateien bleiben erhalten und werden gemeldet; der Ordner wird nur entfernt, wenn er danach leer ist.
GD=$S/glowicons
if [ -d "$GD" ]; then
	while read -r h n; do
		[ -f "$GD/$n" ] || continue
		if [ "$(sha256sum "$GD/$n" | cut -d' ' -f1)" = "$h" ]; then rm -f "$GD/$n"; else echo "HINWEIS: $GD/$n stammt nicht von tunerOS und bleibt erhalten."; fi
	done <<'GLOWEOF'
7982ef6e186c7405baeaad4abd4dbecbc621a07958877858db63f75463c8b640 BundesligaLive.png
d18a891de939ca7069e6efccdaff004c6c2534b29fc0b352259d7054a8308887 BundesligaLive_aktiv.png
67cfd344298e9444e7ad355f23cdf1ecba85201af62466bfe815c4c6d8b4ff0d CrashReporter.png
56ebf11664dad9d53fddece0bb52b7fee43b1edffbd943084e42319af73ef838 CrashReporter_aktiv.png
6db4988c1371afd54cc76ebfe0c016a7c4702e53c3b6d41014f2cad4e004cc36 E2EmbyClient.png
4b953e1cfbc3b92d8663842892e73d81c49e59cf6efe73a451e545f4939fe247 E2EmbyClient_aktiv.png
46c89f79ee07dd4d3b22bcb3136f576a82bcc2387daeac9acfc9c0217ece64a3 E2Rooney.png
dda692a4b51b3401ab6067dd3f9ffb928c1eaa3c81444d5cc2fadda55b5334bf E2Rooney_active.png
ae73ea5cfaf3ed6dd89c1ec75d40b27ce41f42bc287b76345545d6b25cd8f7d8 EnhancedMovieCenter.png
9a59b437dbe57778b43d583c22c4fc4fa0d8dd1a50a9711187435be91fe68b9f EnhancedMovieCenter_aktiv.png
bd5cd20a2b8fee3fc4719084e7ddc88a1b13a55d79e7ca0e18a4d8275bc92792 Feed2.png
6c2a31945326611ef273d023ff6e7f365df4c380341db853fa3daed0f4f2989c Feed2_aktiv.png
99ba08a3b091251cb46aa872110ccc19fa7e16682ad20bbc454ca42b7d309d1c FileCommander.png
f30dd130ab1aee3152c905369ad27e48c28892f0e66bfd7eac163da2f620cc6d FileCommander_aktiv.png
0a632e05228472200c5bffc959390e95253af63a88aefbdad169fb20b238cf11 IMDb.png
53f76159f79507fcd1d3d800adbfc22aa53632eeebf357c78e9cd8ccc9a73158 IMDb_aktiv.png
5b26183d93b0f7306bc8f50f6c179e7a51dc41839ad9541dec3b7f6739f08605 MediaPlayer.png
e107c127ec4990a42e1e5e0da910a5679d7024f6a1b8e7b4330b2bbe5dfb05b7 MediaPlayer_aktiv.png
a43012543fdea198eafef477de71a4f511e7de2956bb74862d7124559d0e9f66 MediaScanner.png
e6bfdc9d7dae97d53cfba1efaf89116341fce0ce235cefe1c235c013878a0b5a MediaScanner_aktiv.png
a87c8e6da3a99ab7325d924beb3a1a1e3e7e6f1a314047f843cc5dc4fe01d33f OpenWebif.png
2c7e97f8c42fa784f38db7b5d56149bd8895f7ce34883bd554d108bf0d9bcc96 OpenWebif_aktiv.png
b2dfd6ae9dc82765f9eefe3a859311cd43499205003723605e67ef1048ee0109 PiconBrowser.png
4fd240df9e9512a5d1cd81fcd905c38df270fc757dd7f03b58e26eb2f5039ecb PiconBrowser_aktiv.png
1082e4220236a95d31ae5f6e9a8877367a3f83c7447c951326278ba062edadf4 PicturePlayer.png
8d72c342cccaa16e3d0315bd2075a32fa696aeedc7de07c7c11690d3c30f002a PicturePlayer_aktiv.png
2769ce2c0dbdd867aa77fba879344f68d00624d2e874789219e09505928a0cf1 ProgrammlistenUpdater.png
5cf683de197aef2c5a38e0b47ada99f8a720b9a955138c9b4db63c4d8f8d0dfa ProgrammlistenUpdater_aktiv.png
d866df7861c8b44034d0f86c7bb2ec88d139a1ef368f7c1ce304c471a9e3388d README_GlowIcons.md
2e8470b0dc98e9fad5a6b0186456c91e6c41fc6005870b407db3911e91f2dd70 RecoveryManager.png
ca3cad46be2f666e3da6acc4d4c13ad2bb3a80d8858fb6f21ba35f0c524c275b RecoveryManager_aktiv.png
ed8d2ba46814fc9bd3eaf917423a59d8d748017e22b6f578c2ad5edc4cd47103 RetroGaming.png
a435c826c1df9f39519924c1b8deaa2d3c1de00e66f4065409db399751be35ee RetroGaming_aktiv.png
87f379f12fc2a1c8f489bd0717c357e1c1b99bd0051859c4f67c3a77f5ad6f9d SHA256SUMS.txt
4fb6c9accac052af27b19acb983992b5cf2d1191db4e3f7cd16e4b9204efbb1a TVSpielfilm.png
fdcbaf4c170503a5e69e2b750922e3efb05766500f4d3cb654f8ed8f133a976a TVSpielfilm_aktiv.png
0bf1c503c5051efd541bb532914b748364331678da96f4a1ab01c23970ca046f TransCodingSettings.png
8d99379f9857fe6ef1b0463d8b68ec325900672464b5e5b7cd70692b4f36fef9 TransCodingSetup_aktiv.png
8ed3b1c5f97aaed4f6827106d412231cb7b0c41db03dba64bd8dc1c881a46cde Tschuessikowski.png
702e189208cc623ec9b2f44c12c60437b187587db25a7143d69b05b4b189475a Tschuessikowski_aktiv.png
98c19d94b42761ee073661d7b0d9d1a1f1dd9037fdfb567184fe21f6690aa09e Vavideo.png
3d5c95f7641576f08d2f1f51dc285a4ce60727a2580a8b1a9045a16ee97ff92c Vavideo_aktiv.png
18ec3b691551c4d4471aa444a302b4dbfc0dae34bbf8462dc8ba6ed3ffe031f9 Weather.png
9aeb82f59f2d718433b4f82122efb3097d8ed704af76c4d8ebd4653439c427e5 Wetter_aktiv.png
3b0d065486dd5ce0a405810117966af843085debe1181fb9198cae45b0c4fab8 YampMusicPlayer.png
61485d7618520b242bf1a0738836c6ac9bb56fc70e39789746336dd2eccc9426 YampMusicPlayer_aktiv.png
e5ea2f60f896dda1b1d191b4ecc3efdb3733f6c307a4bfec060c02462c9237f2 tmdb.png
6d08aee658036d410607481fa9813a1346cfb182bff9b114ed4b6cbc65ebcb86 tmdb_aktiv.png
GLOWEOF
	if ! rmdir "$GD" 2>/dev/null; then echo "HINWEIS: $GD enthält Dateien, die nicht von tunerOS stammen – sie bleiben erhalten und werden nicht verwendet."; fi
fi
for f in "$P/icondesign_glow.png:6a3be4c544565ead2d5bc6297009f9f3539b3615f7bd83da6e315b40724134fb" "$P/icondesign_original.png:e7dd3da9c7dc619b4cb1d57ab798519bb66d573b2e03bc604a32a7877a04952a"; do
	n=${f%%:*}; h=${f##*:}
	[ -f "$n" ] && [ "$(sha256sum "$n" | cut -d' ' -f1)" = "$h" ] && rm -f "$n"
done
# Gespeicherte Auswahl „Icon-Design“ (entfernte Einstellung) nur bei angehaltener Oberfläche direkt austragen; läuft
# Enigma2, verwirft das Plugin den Wert beim nächsten Start (core.py) und Enigma2 schreibt ihn nicht mehr.
if ! pidof enigma2 >/dev/null 2>&1 && [ -f /etc/enigma2/settings ]; then sed -i '/^config\.plugins\.tunerOS\.iconDesign=/d' /etc/enigma2/settings; fi
# Beta 12 r89: Die Skinpart-Funktion aus r88 ist entfernt. Entfernt werden nur Laufzeitdateien, die tunerOS r88 selbst
# erzeugt hat; eigene Dateien in /etc/enigma2/tunerOS/skinparts bleiben erhalten und werden nicht mehr geladen.
G=/etc/enigma2/tunerOS/generated
for f in "$G/skinparts_active.xml" "$G/skinparts_active.xml.tmp" "$G/skinparts_active.json" "$G/skinparts_active.json.tmp" "$G/skinparts_lastgood.xml" "$G/skinparts_lastgood.xml.tmp" "$G/skinparts_lastgood.json" "$G/skinparts_lastgood.json.tmp" "$G/.loading" /etc/enigma2/tunerOS/skinparts_state.json /etc/enigma2/tunerOS/skinparts_state.json.tmp /etc/enigma2/tunerOS/skinparts.disabled; do
	[ -e "$f" ] && rm -f "$f"
done
if [ -f /usr/bin/tuneros-skinparts ] && grep -q "tunerOS Skinparts" /usr/bin/tuneros-skinparts; then rm -f /usr/bin/tuneros-skinparts; fi
for d in "$S/skinparts/examples/skinpart_template" "$S/skinparts/examples/skinpart_emc_modern_horizon" "$S/skinparts/examples" "$S/skinparts"; do
	if [ -d "$d" ] && [ -z "$(ls -A "$d")" ]; then rmdir "$d"; fi
done
[ -d "$S/skinparts" ] && echo "HINWEIS: $S/skinparts enthält noch Dateien, die nicht von tunerOS stammen – sie bleiben erhalten und werden nicht geladen."
# Beta 7: Altlasten früherer Betas – Ordner mit alter Schreibweise „TunerOS“ (nur wenn er eine tunerOS-skin.xml enthält
# und nicht der aktive Skin ist) und Bytecode neben den Quellen (nur TunerOS*-Dateien in Converter/Renderer)
O=/usr/share/enigma2/TunerOS
if [ -d "$O" ] && grep -qi "tunerOS" "$O/skin.xml" 2>/dev/null && ! grep -q '^config.skin.primary_skin=TunerOS/' /etc/enigma2/settings 2>/dev/null; then rm -rf "$O"; fi
for d in /usr/lib/enigma2/python/Components/Converter /usr/lib/enigma2/python/Components/Renderer; do
	for f in "$d"/TunerOS*.pyc "$d"/TunerOS*.pyo; do [ -f "$f" ] && rm -f "$f"; done
done
rm -f "$P"/*.pyc 2>/dev/null
# Beta 14: Python-Dateien von tunerOS jetzt übersetzen (mit der Python-Version des Receivers) – der erste Start der
# Oberfläche nach dem Update muss das dann nicht mehr tun. Nur tunerOS-eigene Dateien; Fehler werden angezeigt.
# r127: nur wenn das Image compileall und py_compile mitbringt (OpenATV 8.1 beta: py_compile fehlt)
if python3 -c "import compileall, py_compile" 2>/dev/null; then
	python3 -m compileall -q "$P" /usr/lib/enigma2/python/Components/Converter/TunerOS*.py /usr/lib/enigma2/python/Components/Renderer/TunerOS*.py >/dev/null || echo "HINWEIS: Vorübersetzen nicht vollständig – Enigma2 übersetzt beim Start selbst."
else
	echo "HINWEIS: Python-Modul py_compile fehlt in diesem Image – Vorübersetzen übersprungen, Enigma2 übersetzt beim Start selbst."
fi
# Beta 6: Reste der OpenATV-Skin-Einrichtung („tunerOS pro“) im tunerOS-Ordner entfernen – tunerOS hat keine mySkin-Teile
[ -L "$S/mySkin" ] && rm -f "$S/mySkin"
[ -d "$S/mySkin_off" ] && rmdir "$S/mySkin_off" 2>/dev/null
# RC1 r97: Abschluss. Alle Prüfungen oben sind bestanden (sonst Abbruch mit Fehler). Die Oberfläche wird erst neu
# gestartet, wenn opkg vollständig beendet ist (auch weitere Pakete desselben Aufrufs) – über OpenWebif mit
# TryQuitMainloop(3), d. h. genau wie „Oberfläche neu starten“ im Menü: Einstellungen werden gespeichert, laufende
# Aufnahmen werden vorher abgefragt. Kein Neustart des Receivers. Ohne erreichbares OpenWebif: nur ein Hinweis.
# r98: Zwischenspeicher früherer Versionen lagen in /etc/enigma2 und landeten in jeder Einstellungssicherung. Sie sind
# jederzeit neu erzeugbar (jetzt /home/root/.cache/tunerOS, von OpenATV nicht gesichert). Eigene Symbole bleiben.
rm -rf /etc/enigma2/tunerOS/cache /etc/enigma2/tunerOS/generated
# r98: Installationspaket für die Wiederherstellung. OpenATV installiert bei der Wiederherstellung (auch FastRestore)
# Pakete aus /media/{hdd,usb,mmc,cf}/images/ipk (Screens/BackupRestore.py, RestorePlugins). Eine Kopie des gerade
# installierten Pakets dort genügt – kein Internet nötig, keine tausend Einzeldateien in der Sicherung.
REV=$(sed 's/.*-//' $S/VERSION 2>/dev/null)
SRC=""
for f in $(ls -t /tmp/enigma2-plugin-skins-tuneros_*_all.ipk /home/root/enigma2-plugin-skins-tuneros_*_all.ipk /media/*/enigma2-plugin-skins-tuneros_*_all.ipk /media/*/images/ipk/enigma2-plugin-skins-tuneros_*_all.ipk 2>/dev/null); do
	case "$f" in *"-$REV""_all.ipk") SRC="$f"; break;; esac
done
LOC=$(grep '^config.plugins.configurationbackup.backuplocation=' /etc/enigma2/settings 2>/dev/null | cut -d= -f2); LOC=${LOC:-/media/hdd/}; LOC=${LOC%/}
DST=""
for m in "$LOC" /media/hdd /media/usb /media/mmc /media/cf; do
	case "$m" in /media/hdd|/media/usb|/media/mmc|/media/cf) ;; *) continue;; esac
	grep -q " $m " /proc/mounts && { DST="$m/images/ipk"; break; }
done
if [ -n "$SRC" ] && [ -n "$DST" ]; then
	mkdir -p "$DST"
	N="$DST/$(basename "$SRC")"
	if ! cmp -s "$SRC" "$N"; then cp "$SRC" "$N.tmp" && mv "$N.tmp" "$N" || { rm -f "$N.tmp"; echo "Warning: could not store the tunerOS package in $DST for restore."; }; fi
	[ -f "$N" ] && for o in "$DST"/enigma2-plugin-skins-tuneros_*_all.ipk; do [ "$o" = "$N" ] || rm -f "$o"; done
elif [ -z "$DST" ]; then
	echo "Note: no backup drive (hdd/usb) mounted - the tunerOS package was not stored for a later settings restore."
fi
# r98: Neuinstallation nach einer Wiederherstellung – tunerOS war laut gesichertem Merker aktiv, OpenATV hat beim Start
# ohne tunerOS auf den Standard-Skin gewechselt -> tunerOS aktiviert sich beim nächsten Start einmal selbst.
if [ "$(cat $B/.r97-mode 2>/dev/null)" = "install" ] && [ -f $B/skin-active ]; then
	grep -q '^config.skin.primary_skin=tunerOS/skin.xml' /etc/enigma2/settings 2>/dev/null || touch $B/restore-activate
fi
# r98: Hinweis, wenn der Programmordner in der eigenen Zusatzliste der OpenATV-Sicherung steht (nicht ändern – Nutzerwahl)
if grep '^config.plugins.configurationbackup.backupdirs=' /etc/enigma2/settings 2>/dev/null | grep -q "/usr/share/enigma2/tunerOS\|'/usr/share/enigma2/'\|'/usr/share/enigma2'\|'/usr/share/'\|'/usr/'"; then
	echo "Note: your OpenATV backup list (additional folders) contains the tunerOS program folder. This makes settings backups very slow and is not needed: tunerOS restores itself from images/ipk. Remove it under Backup > Additional files/folders."
fi
# RC2 r110: die Display-Skins tunerOS-LCD-Modern/-Minimal entfallen (LCD Collection in tunerOS-LCD) – gewählte Einstellung übernehmen
SETF=/etc/enigma2/settings
if [ -f "$SETF" ] && grep -q '^config\.skin\.display_skin=tunerOS-LCD-\(Modern\|Minimal\)/skin_display\.xml$' "$SETF"; then
	if grep -q '^config\.skin\.display_skin=tunerOS-LCD-Minimal/' "$SETF"; then V=minimal; else V=card; fi
	sed -i 's#^config\.skin\.display_skin=tunerOS-LCD-\(Modern\|Minimal\)/skin_display\.xml$#config.skin.display_skin=tunerOS-LCD/skin_display.xml#' "$SETF"
	grep -q '^config\.plugins\.tunerOS\.lcdTv=' "$SETF" || echo "config.plugins.tunerOS.lcdTv=$V" >> "$SETF"
	mkdir -p /etc/enigma2/tunerOS && touch /etc/enigma2/tunerOS/lcd_tv_$V
	echo "Front display: tunerOS-LCD ($V)"
fi
M=$(cat $B/.r97-mode 2>/dev/null); rm -f $B/.r97-mode
if [ "$M" = "install" ]; then echo "Installation completed successfully."; else echo "Update completed successfully."; fi
case "$SK" in tunerOS/skin.xml) ;; *) echo "Note: tunerOS becomes active after selecting it in Menu > Settings > System > Skin.";; esac
if pidof enigma2 >/dev/null 2>&1; then
	PORT=$(grep '^config.OpenWebif.port=' /etc/enigma2/settings 2>/dev/null | cut -d= -f2); PORT=${PORT:-80}
	if wget -q -T 3 -O /dev/null "http://127.0.0.1:$PORT/api/powerstate" 2>/dev/null; then
		echo "Restarting Enigma2 …"
		( i=0; while pidof opkg >/dev/null 2>&1 && [ $i -lt 3600 ]; do sleep 1; i=$((i+1)); done
		  pidof opkg >/dev/null 2>&1 && exit 0   # opkg läuft nach einer Stunde noch: nicht eingreifen
		  sleep 1; wget -q -T 5 -O /dev/null "http://127.0.0.1:$PORT/api/powerstate?newstate=3" ) </dev/null >/dev/null 2>&1 &
	else
		echo "Please restart Enigma2 (Menu > Standby / Restart > Restart GUI) to load tunerOS."
	fi
fi
exit 0
}
pkg_prerm:${PN}() {
# tunerOS Beta 12 – vor dem Entfernen bzw. Ersetzen: zur Laufzeit erzeugte Python-Zwischendateien nur der tunerOS-eigenen
# Dateien entfernen, damit opkg die Ordner vollständig löschen kann (keine Platzhalter außerhalb des Namens TunerOS*).
P=/usr/lib/enigma2/python/Plugins/Extensions/tunerOS
C=/usr/lib/enigma2/python/Components
rm -rf "$P/__pycache__"
rm -f $C/Converter/__pycache__/TunerOS*.pyc $C/Renderer/__pycache__/TunerOS*.pyc
exit 0
}
pkg_postrm:${PN}() {
# tunerOS Beta 12 – sauberes Entfernen. Nur tunerOS-eigene Ordner und Dateien; keine fremden Plugins, keine Systemdateien.
# Persönliche Daten bleiben: eigene App-Symbole (/etc/enigma2/tunerOS/customicons), Sicherungen
# (/etc/enigma2/tunerOS-backup) und die tunerOS-Einstellungen in /etc/enigma2/settings (für eine spätere Neuinstallation).
S=/usr/share/enigma2/tunerOS
P=/usr/lib/enigma2/python/Plugins/Extensions/tunerOS
L=/usr/share/enigma2/display/tunerOS-LCD
C=/usr/lib/enigma2/python/Components
E=/etc/enigma2
SET=$E/settings
STATE=$E/tunerOS-backup/previous.json
case "$1" in
remove|purge)
	# Programmordner (inkl. zur Laufzeit erzeugter Grafiken, Theme-Verweis, *.pyc neben den Quellen älterer Versionen)
	rm -rf "$P" "$S" "$L"
	# Bytecode der tunerOS-Converter/-Renderer: nur Dateien mit dem Namensanfang TunerOS in genau diesen zwei Ordnern
	for d in "$C/Converter" "$C/Renderer"; do
		for f in "$d"/TunerOS*.pyc "$d"/TunerOS*.pyo "$d"/__pycache__/TunerOS*.pyc; do
			[ -f "$f" ] && rm -f "$f"
		done
	done
	# r78: Verweis auf das TMDb-Logo nur entfernen, wenn er von tunerOS stammt (zeigt in den tunerOS-Ordner)
	T=/usr/lib/enigma2/python/Plugins/Extensions/tmdb/pic/tmdb.png
	[ -L "$T" ] && [ "$(readlink "$T")" = "$P/tmdb_logo.png" ] && rm -f "$T"
	# Zur Laufzeit erzeugte Zwischenstände (keine Nutzerdaten)
	rm -rf "$E/tunerOS/cache" "$E/tunerOS_previews"
	# r89: erzeugte Modern-Horizon-Grafiken und ggf. Laufzeitreste von r88 – keine Nutzerdaten
	rm -rf "$E/tunerOS/generated"
	rm -rf /home/root/.cache/tunerOS "$E/tunerOS-backup/restore-activate" "$E/tunerOS-backup/skin-active"  # r98
	rm -f "$E/tunerOS/perflog" "$E/tunerOS-weather.dat" "$E/.tuneros_restart_standby"
	rm -f /tmp/tuneros_start.txt /tmp/tuneros_perf.txt
	rm -rf /tmp/tuneros_tempbar
	# Ordner /etc/enigma2/tunerOS nur entfernen, wenn er jetzt leer ist (eigene App-Symbole bleiben sonst erhalten)
	rmdir "$E/tunerOS" 2>/dev/null
	# Altlasten früherer Betas (nur eindeutig tunerOS-eigene Ordner, nie der aktive Skin)
	for old in /usr/share/enigma2/tunerOS-vorher /usr/share/enigma2/tunerOS-vorher.neu /usr/share/enigma2/TunerOS; do
		[ -d "$old" ] || continue
		grep -q "^config.skin.primary_skin=${old#/usr/share/enigma2/}/" "$SET" 2>/dev/null && continue
		grep -qi "tunerOS" "$old/skin.xml" 2>/dev/null && rm -rf "$old"
	done
	if [ "$1" = "purge" ]; then rm -rf "$E/tunerOS"; fi
	if ! pidof enigma2 >/dev/null 2>&1; then
		# Enigma2 läuft nicht: tunerOS-eigene Einträge direkt in den Einstellungen zurücknehmen. Läuft Enigma2, erledigt
		# das Plugin beim Neuladen der Pluginliste (removalCleanup) und Enigma2 speichert beim Beenden.
		if grep -q '^config.skin.primary_skin=tunerOS/' "$SET" 2>/dev/null; then
			sed -i '/^config\.skin\.primary_skin=tunerOS\//d;/^config\.channelSelection\.screenStyle=ChannelSelectionTunerOS/d;/^config\.channelSelection\.widgetStyle=TunerOS/d' "$SET"
			echo "tunerOS war aktiv: Skin-Einträge entfernt – Enigma2 startet mit dem Standard-Skin."
		fi
		sed -i '/^config\.skin\.display_skin=tunerOS-LCD\(-Modern\|-Minimal\)\?\//d' "$SET" 2>/dev/null  # RC2: alle drei Display-Skins
		# „Grafische Schalter: Ja“ nur zurücknehmen, wenn es nachweislich von tunerOS stammt (Merker in previous.json)
		if grep -q '"bg_owned": *true\|"boolean_graphic": *false' "$STATE" 2>/dev/null; then
			sed -i '/^config\.usage\.boolean_graphic=True$/d' "$SET"
			python3 -c 'import json,sys; p=sys.argv[1]; d=json.load(open(p)); d.pop("bg_owned",None); d.pop("boolean_graphic",None); json.dump(d,open(p,"w"),indent=1)' "$STATE" 2>/dev/null
		fi
	elif grep -q '^config.skin.primary_skin=tunerOS/' "$SET" 2>/dev/null; then
		echo "tunerOS war aktiv: Beim nächsten Start wird der vorherige bzw. der Standard-Skin geladen. Bitte die Oberfläche neu starten."
	fi
	echo "tunerOS entfernt. Erhalten bleiben: Einstellungssicherungen ($E/tunerOS-backup) und eigene App-Symbole ($E/tunerOS/customicons, falls vorhanden)."
	;;
esac
exit 0
}
