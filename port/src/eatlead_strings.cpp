// eatlead - the port's UI text. See eatlead_strings.h.
//
// English is the reference. The French, German, Italian and Spanish texts are drafts to be checked
// by a native speaker before a release (notes/settings-menu.md). French puts a no-break space
// (U+00A0) before ? ! : and %.

#include "eatlead_strings.h"

#include <array>

namespace eatlead {

namespace {

struct Text {
  std::string_view key;
  std::array<std::string_view, static_cast<size_t>(Lang::kCount)> text;  // eng fre ger ita spa
};

#define NB " "

constexpr Text kTexts[] = {
    // Frame
    {"title", {"PC Settings", "Paramètres PC", "PC-Einstellungen", "Impostazioni PC", "Ajustes de PC"}},
    {"page.display", {"Display", "Affichage", "Anzeige", "Schermo", "Pantalla"}},
    {"page.graphics", {"Graphics", "Graphismes", "Grafik", "Grafica", "Gráficos"}},
    {"page.controls", {"Controls", "Commandes", "Steuerung", "Controlli", "Controles"}},
    {"page.keys", {"Key bindings", "Touches", "Tastenbelegung", "Tasti", "Teclas"}},
    {"page.gameplay", {"Game", "Jeu", "Spiel", "Gioco", "Juego"}},
    {"page.updates", {"Updates", "Mises à jour", "Updates", "Aggiornamenti", "Actualizaciones"}},
    {"prompt.select", {"Select", "Sélectionner", "Auswählen", "Seleziona", "Seleccionar"}},
    {"prompt.change", {"Change", "Modifier", "Ändern", "Cambia", "Cambiar"}},
    {"prompt.back", {"Back", "Retour", "Zurück", "Indietro", "Atrás"}},
    {"prompt.default", {"Default", "Par défaut", "Standard", "Predefinito", "Predeterminado"}},
    {"prompt.page", {"Page", "Page", "Seite", "Pagina", "Página"}},
    {"prompt.restart", {"Restart now", "Redémarrer", "Jetzt neu starten", "Riavvia ora", "Reiniciar ahora"}},
    {"prompt.add_key", {"Add key", "Ajouter une touche", "Taste hinzufügen", "Aggiungi tasto", "Añadir tecla"}},
    {"prompt.remove_key", {"Remove key", "Retirer une touche", "Taste entfernen", "Rimuovi tasto", "Quitar tecla"}},
    {"prompt.yes", {"Yes", "Oui", "Ja", "Sì", "Sí"}},
    {"prompt.no", {"No", "Non", "Nein", "No", "No"}},
    // The cutscene and movie skip prompts (eatlead_cutscenes): "{first}, then {second}" is two
    // presses in a row, such as START, then Y.
    {"prompt.skip_cutscene",
     {"Skip cutscene", "Passer la cinématique", "Zwischensequenz überspringen", "Salta la scena",
      "Saltar escena"}},
    {"prompt.skip", {"Skip", "Passer", "Überspringen", "Salta", "Saltar"}},
    {"prompt.then",
     {"{first}, then {second}", "{first}, puis {second}", "{first}, dann {second}", "{first}, poi {second}",
      "{first}, luego {second}"}},
    {"tag.restart", {"Restart", "Redémarrage", "Neustart", "Riavvio", "Reinicio"}},
    {"tag.next_start", {"Next start", "Prochain lancement", "Nächster Start", "Prossimo avvio", "Próximo inicio"}},
    {"tag.locked", {"Locked", "Verrouillé", "Gesperrt", "Bloccato", "Bloqueado"}},
    {"banner.pending",
     {"Changes that apply after a restart: {n}", "Modifications appliquées au redémarrage" NB ": {n}",
      "Änderungen nach einem Neustart: {n}", "Modifiche attive dopo il riavvio: {n}",
      "Cambios que se aplican al reiniciar: {n}"}},
    {"confirm.restart_level",
     {"Restart now? Progress since the last checkpoint will be lost.",
      "Redémarrer maintenant" NB "? La progression depuis le dernier point de contrôle sera perdue.",
      "Jetzt neu starten? Der Fortschritt seit dem letzten Kontrollpunkt geht verloren.",
      "Riavviare ora? I progressi dall'ultimo checkpoint andranno persi.",
      "¿Reiniciar ahora? Se perderá el progreso desde el último punto de control."}},
    {"confirm.reset_page",
     {"Reset every setting on this page to its default?",
      "Rétablir les valeurs par défaut de cette page" NB "?",
      "Alle Einstellungen dieser Seite auf Standard zurücksetzen?",
      "Ripristinare i valori predefiniti di questa pagina?",
      "¿Restablecer los valores predeterminados de esta página?"}},
    {"confirm.reset_all",
     {"Reset all PC settings to their defaults?", "Rétablir tous les paramètres PC par défaut" NB "?",
      "Alle PC-Einstellungen auf Standard zurücksetzen?",
      "Ripristinare tutte le impostazioni PC predefinite?",
      "¿Restablecer todos los ajustes de PC a sus valores predeterminados?"}},
    {"confirm.rollback",
     {"Go back to the previous version at the next start?",
      "Revenir à la version précédente au prochain lancement" NB "?",
      "Beim nächsten Start zur vorherigen Version zurückkehren?",
      "Tornare alla versione precedente al prossimo avvio?",
      "¿Volver a la versión anterior en el próximo inicio?"}},
    {"capture.title",
     {"Press a key or mouse button for: {action}",
      "Appuyez sur une touche ou un bouton de souris pour" NB ": {action}",
      "Taste oder Maustaste drücken für: {action}",
      "Premi un tasto o un pulsante del mouse per: {action}",
      "Pulsa una tecla o un botón del ratón para: {action}"}},
    {"capture.hint",
     {"Hold Escape to cancel (on a pad, hold LT and RT).",
      "Maintenez Échap pour annuler (sur une manette, maintenez LT et RT).",
      "Zum Abbrechen Esc halten (am Controller LT und RT halten).",
      "Tieni premuto Esc per annullare (sul controller, tieni premuti LT e RT).",
      "Mantén Esc para cancelar (en el mando, mantén LT y RT)."}},

    // Values
    {"val.on", {"On", "Activé", "An", "Sì", "Sí"}},
    {"val.off", {"Off", "Désactivé", "Aus", "No", "No"}},
    {"val.windowed", {"Windowed", "Fenêtré", "Fenster", "Finestra", "Ventana"}},
    {"val.borderless",
     {"Borderless fullscreen", "Plein écran sans bordure", "Randloses Vollbild",
      "Schermo intero senza bordi", "Pantalla completa sin bordes"}},
    {"val.exclusive",
     {"Exclusive fullscreen", "Plein écran exclusif", "Exklusives Vollbild", "Schermo intero esclusivo",
      "Pantalla completa exclusiva"}},
    {"val.game_choice", {"Game's choice", "Choix du jeu", "Wie im Spiel", "Scelta del gioco", "Elección del juego"}},
    {"val.auto", {"Auto", "Auto", "Automatisch", "Automatico", "Automático"}},
    {"val.always", {"Always", "Toujours", "Immer", "Sempre", "Siempre"}},
    {"val.aim_direct", {"Direct", "Directe", "Direkt", "Diretta", "Directa"}},
    {"val.aim_stick", {"Through the stick", "Via le stick", "Über den Stick", "Tramite stick", "A través del stick"}},
    {"val.bilinear", {"Bilinear", "Bilinéaire", "Bilinear", "Bilineare", "Bilineal"}},
    {"val.fxaa_extreme", {"FXAA Extreme", "FXAA extrême", "FXAA extrem", "FXAA estremo", "FXAA extremo"}},
    {"val.follow_system", {"Follow the system", "Comme le système", "Wie das System", "Come il sistema", "Como el sistema"}},
    {"val.stable", {"Stable", "Stable", "Stabil", "Stabile", "Estable"}},
    {"val.beta", {"Beta", "Bêta", "Beta", "Beta", "Beta"}},
    {"val.scheduled", {"Scheduled", "Prévu", "Geplant", "Programmato", "Programado"}},
    {"val.show", {"Show", "Afficher", "Anzeigen", "Mostra", "Mostrar"}},
    {"val.hide", {"Hide", "Masquer", "Ausblenden", "Nascondi", "Ocultar"}},
    {"val.none", {"Nothing", "Rien", "Nichts", "Niente", "Nada"}},
    {"val.unbound", {"(none)", "(aucune)", "(keine)", "(nessuno)", "(ninguna)"}},

    // Display
    {"row.fps", {"Frame rate", "Fréquence d'images", "Bildrate", "Frequenza fotogrammi", "Velocidad de fotogramas"}},
    {"help.fps",
     {"60 uses the engine's own 60 Hz mode. 30 is the original console speed.",
      "60 utilise le mode 60 Hz du moteur. 30 correspond à la version console d'origine.",
      "60 nutzt den 60-Hz-Modus der Engine. 30 entspricht der ursprünglichen Konsolenfassung.",
      "60 usa la modalità a 60 Hz del motore. 30 è la velocità originale della console.",
      "60 usa el modo de 60 Hz del motor. 30 es la velocidad original de la consola."}},
    {"row.window", {"Window mode", "Mode d'affichage", "Fenstermodus", "Modalità finestra", "Modo de ventana"}},
    {"help.window",
     {"Borderless fullscreen switches instantly. Exclusive fullscreen changes the display mode.",
      "Le plein écran sans bordure change instantanément. Le plein écran exclusif change le mode de l'écran.",
      "Randloses Vollbild wechselt sofort. Exklusives Vollbild ändert den Anzeigemodus.",
      "Lo schermo intero senza bordi cambia all'istante. Quello esclusivo cambia la modalità del monitor.",
      "La pantalla completa sin bordes cambia al instante. La exclusiva cambia el modo de pantalla."}},
    {"row.monitor", {"Display", "Écran", "Bildschirm", "Monitor", "Pantalla"}},
    {"help.monitor",
     {"The display the game opens on, counted from 1.", "L'écran sur lequel le jeu s'ouvre, en partant de 1.",
      "Der Bildschirm, auf dem das Spiel läuft, ab 1 gezählt.", "Il monitor su cui si apre il gioco, contando da 1.",
      "La pantalla en la que se abre el juego, contando desde 1."}},
    {"row.frame_limit", {"Frame limit", "Limite d'images", "Bildratenlimit", "Limite fotogrammi", "Límite de fotogramas"}},
    {"help.frame_limit",
     {"Caps how often the window is redrawn. The game's own speed does not change.",
      "Limite la fréquence de rafraîchissement de la fenêtre. La vitesse du jeu ne change pas.",
      "Begrenzt, wie oft das Fenster neu gezeichnet wird. Das Spieltempo ändert sich nicht.",
      "Limita quante volte la finestra viene ridisegnata. La velocità del gioco non cambia.",
      "Limita cuántas veces se redibuja la ventana. La velocidad del juego no cambia."}},
    {"row.tearing", {"Allow tearing (VRR)", "Autoriser le tearing (VRR)", "Tearing erlauben (VRR)", "Consenti tearing (VRR)", "Permitir tearing (VRR)"}},
    {"help.tearing",
     {"Lets variable refresh rate displays (G-Sync, FreeSync) show frames as soon as they are ready.",
      "Permet aux écrans à fréquence variable (G-Sync, FreeSync) d'afficher les images dès qu'elles sont prêtes.",
      "Lässt Bildschirme mit variabler Bildwiederholrate (G-Sync, FreeSync) Bilder sofort anzeigen.",
      "Permette ai monitor a frequenza variabile (G-Sync, FreeSync) di mostrare i fotogrammi appena pronti.",
      "Permite que las pantallas de frecuencia variable (G-Sync, FreeSync) muestren cada fotograma en cuanto está listo."}},
    {"row.letterbox", {"Keep aspect ratio", "Conserver le format", "Seitenverhältnis beibehalten", "Mantieni proporzioni", "Mantener relación de aspecto"}},
    {"help.letterbox",
     {"On: black bars instead of stretching the picture to the window.",
      "Activé" NB ": bandes noires au lieu d'étirer l'image.",
      "An: schwarze Balken statt eines gestreckten Bildes.", "Sì: bande nere invece di allungare l'immagine.",
      "Sí: franjas negras en lugar de estirar la imagen."}},
    {"row.cursor", {"Hide the mouse cursor", "Masquer le curseur", "Mauszeiger ausblenden", "Nascondi il puntatore", "Ocultar el cursor"}},
    {"help.cursor",
     {"Hide the cursor over the window after it has been still this long.",
      "Masquer le curseur sur la fenêtre quand il reste immobile aussi longtemps.",
      "Den Mauszeiger über dem Fenster ausblenden, wenn er so lange stillsteht.",
      "Nascondi il puntatore sulla finestra quando resta fermo così a lungo.",
      "Ocultar el cursor sobre la ventana cuando lleva este tiempo quieto."}},

    // Graphics
    {"row.res_scale", {"Resolution scale", "Échelle de résolution", "Auflösungsskalierung", "Scala di risoluzione", "Escala de resolución"}},
    {"help.res_scale",
     {"Draws the game at a multiple of 720p, then scales it to the window. Higher is sharper and slower.",
      "Dessine le jeu à un multiple de 720p, puis l'adapte à la fenêtre. Plus haut" NB ": plus net, plus lent.",
      "Berechnet das Spiel in einem Vielfachen von 720p und skaliert es auf das Fenster. Höher ist schärfer und langsamer.",
      "Disegna il gioco a un multiplo di 720p e lo adatta alla finestra. Più alto è più nitido e più lento.",
      "Dibuja el juego a un múltiplo de 720p y lo ajusta a la ventana. Más alto: más nítido y más lento."}},
    {"row.aniso", {"Texture filtering", "Filtrage des textures", "Texturfilterung", "Filtro texture", "Filtrado de texturas"}},
    {"help.aniso",
     {"Anisotropic filtering keeps floors and walls sharp at an angle.",
      "Le filtrage anisotrope garde les sols et les murs nets vus de biais.",
      "Anisotrope Filterung hält schräg gesehene Böden und Wände scharf.",
      "Il filtro anisotropico mantiene nitidi pavimenti e pareti visti di sbieco.",
      "El filtrado anisotrópico mantiene nítidos los suelos y paredes vistos en ángulo."}},
    {"row.upscaler", {"Upscaling", "Mise à l'échelle", "Hochskalierung", "Upscaling", "Escalado"}},
    {"help.upscaler",
     {"How the picture is scaled to the window. FSR and CAS sharpen it.",
      "Comment l'image est adaptée à la fenêtre. FSR et CAS l'accentuent.",
      "Wie das Bild auf das Fenster skaliert wird. FSR und CAS schärfen es nach.",
      "Come l'immagine viene adattata alla finestra. FSR e CAS la rendono più nitida.",
      "Cómo se escala la imagen a la ventana. FSR y CAS la enfocan."}},
    {"row.sharpness", {"Sharpness", "Netteté", "Schärfe", "Nitidezza", "Nitidez"}},
    {"help.sharpness",
     {"How strongly the picture is sharpened.", "Intensité de l'accentuation de l'image.",
      "Wie stark das Bild nachgeschärft wird.", "Quanto viene accentuata la nitidezza dell'immagine.",
      "Cuánto se enfoca la imagen."}},
    {"row.fsr_passes", {"FSR passes", "Passes FSR", "FSR-Durchgänge", "Passaggi FSR", "Pasadas de FSR"}},
    {"help.fsr_passes",
     {"Each pass scales by up to 2x. Fewer passes are faster.",
      "Chaque passe agrandit jusqu'à 2x. Moins de passes, c'est plus rapide.",
      "Jeder Durchgang skaliert bis zu 2x. Weniger Durchgänge sind schneller.",
      "Ogni passaggio scala fino a 2x. Meno passaggi sono più veloci.",
      "Cada pasada escala hasta 2x. Menos pasadas es más rápido."}},
    {"row.dither", {"Dithering", "Tramage", "Dithering", "Dithering", "Tramado"}},
    {"help.dither",
     {"Hides colour banding on 8-bit displays.", "Masque les bandes de couleur sur les écrans 8 bits.",
      "Verbirgt Farbabstufungen auf 8-Bit-Bildschirmen.", "Nasconde le bande di colore sugli schermi a 8 bit.",
      "Oculta las bandas de color en pantallas de 8 bits."}},
    {"row.fxaa", {"Anti-aliasing (FXAA)", "Anticrénelage (FXAA)", "Kantenglättung (FXAA)", "Anti-aliasing (FXAA)", "Antialiasing (FXAA)"}},
    {"help.fxaa",
     {"Smooths jagged edges after the frame is drawn. Not needed at 2x and above.",
      "Adoucit les contours crénelés. Inutile à partir de 2x.",
      "Glättet gezackte Kanten. Ab 2x nicht nötig.",
      "Ammorbidisce i bordi seghettati. Non serve da 2x in su.",
      "Suaviza los bordes dentados. No hace falta a partir de 2x."}},
    {"row.fov", {"Field of view", "Champ de vision", "Sichtfeld", "Campo visivo", "Campo de visión"}},
    {"help.fov",
     {"The gameplay camera's horizontal field of view. 60 is the original. Zoom, cutscenes and menus keep theirs.",
      "Champ de vision horizontal de la caméra en jeu. 60 est l'original. Le zoom, les cinématiques et les menus gardent le leur.",
      "Horizontales Sichtfeld der Spielkamera. 60 ist das Original. Zoom, Zwischensequenzen und Menüs behalten ihres.",
      "Campo visivo orizzontale della telecamera di gioco. 60 è l'originale. Zoom, filmati e menu mantengono il loro.",
      "Campo de visión horizontal de la cámara de juego. 60 es el original. El zoom, las cinemáticas y los menús mantienen el suyo."}},
    {"row.advanced", {"Advanced", "Avancé", "Erweitert", "Avanzate", "Avanzado"}},
    {"help.advanced",
     {"Settings for testing and troubleshooting.", "Réglages pour les tests et le dépannage.",
      "Einstellungen für Tests und Fehlersuche.", "Impostazioni per test e risoluzione dei problemi.",
      "Ajustes para pruebas y resolución de problemas."}},
    {"row.render_path", {"Render path", "Méthode de rendu", "Renderpfad", "Percorso di rendering", "Ruta de renderizado"}},
    {"help.render_path",
     {"RTV is fast and correct with the decal fix. ROV is slower and only for testing.",
      "RTV est rapide et correct avec la correction des décalcomanies. ROV est plus lent, pour les tests.",
      "RTV ist schnell und mit der Decal-Korrektur fehlerfrei. ROV ist langsamer, nur zum Testen.",
      "RTV è veloce e corretto con la correzione delle decal. ROV è più lento, solo per test.",
      "RTV es rápido y correcto con la corrección de calcomanías. ROV es más lento, solo para pruebas."}},
    {"row.depth_fix", {"Decal flicker fix", "Correction des décalcomanies", "Decal-Flacker-Korrektur", "Correzione sfarfallio decal", "Corrección de parpadeo de calcomanías"}},
    {"help.depth_fix",
     {"Stops labels and decals flickering with RTV. Leave it on.",
      "Empêche les étiquettes et décalcomanies de scintiller avec RTV. À laisser activé.",
      "Verhindert flackernde Aufkleber und Decals mit RTV. Anlassen.",
      "Evita lo sfarfallio di etichette e decal con RTV. Lasciala attiva.",
      "Evita que etiquetas y calcomanías parpadeen con RTV. Déjalo activado."}},

    // Controls
    {"row.kbm_mode", {"Keyboard and mouse", "Clavier et souris", "Tastatur und Maus", "Tastiera e mouse", "Teclado y ratón"}},
    {"help.kbm_mode",
     {"Auto follows the device you used last. Off leaves the keyboard and mouse unused in game.",
      "Auto suit le dernier appareil utilisé. Désactivé ignore le clavier et la souris en jeu.",
      "Automatisch folgt dem zuletzt benutzten Gerät. Aus ignoriert Tastatur und Maus im Spiel.",
      "Automatico segue l'ultimo dispositivo usato. No ignora tastiera e mouse nel gioco.",
      "Automático sigue el último dispositivo usado. No ignora el teclado y el ratón en el juego."}},
    {"row.aim", {"Mouse aim", "Visée à la souris", "Mauszielen", "Mira col mouse", "Apuntado con ratón"}},
    {"help.aim",
     {"Direct turns the camera like a PC shooter. Through the stick uses the game's own stick curve.",
      "Directe tourne la caméra comme un jeu de tir PC. Via le stick utilise la courbe du stick du jeu.",
      "Direkt dreht die Kamera wie in einem PC-Shooter. Über den Stick nutzt die Stickkurve des Spiels.",
      "Diretta ruota la telecamera come uno sparatutto per PC. Tramite stick usa la curva dello stick del gioco.",
      "Directa gira la cámara como un shooter de PC. A través del stick usa la curva del stick del juego."}},
    {"row.sensitivity", {"Mouse sensitivity", "Sensibilité de la souris", "Mausempfindlichkeit", "Sensibilità mouse", "Sensibilidad del ratón"}},
    {"help.sensitivity",
     {"Degrees the view turns per mouse count.", "Degrés de rotation par unité de souris.",
      "Grad Drehung pro Mauseinheit.", "Gradi di rotazione per unità del mouse.",
      "Grados que gira la vista por unidad del ratón."}},
    {"row.zoom_sens", {"Zoom sensitivity", "Sensibilité au zoom", "Zoom-Empfindlichkeit", "Sensibilità con zoom", "Sensibilidad con zoom"}},
    {"help.zoom_sens",
     {"Sensitivity multiplier while zoomed.", "Multiplicateur de sensibilité pendant le zoom.",
      "Empfindlichkeitsfaktor beim Zoomen.", "Moltiplicatore di sensibilità durante lo zoom.",
      "Multiplicador de sensibilidad con zoom."}},
    {"row.stick_rate", {"Stick turn speed", "Vitesse de rotation du stick", "Stick-Drehgeschwindigkeit", "Velocità di rotazione stick", "Velocidad de giro del stick"}},
    {"help.stick_rate",
     {"The mouse speed that equals a fully pushed stick. Faster movement is clipped.",
      "La vitesse de souris qui équivaut au stick poussé à fond. Au-delà, elle est plafonnée.",
      "Die Mausgeschwindigkeit, die einem voll gedrückten Stick entspricht. Schnellere Bewegung wird begrenzt.",
      "La velocità del mouse pari allo stick spinto al massimo. Oltre viene limitata.",
      "La velocidad del ratón que equivale al stick a fondo. Lo que pase de ahí se recorta."}},
    {"row.invert_y", {"Invert mouse Y", "Inverser l'axe Y de la souris", "Maus-Y-Achse umkehren", "Inverti asse Y del mouse", "Invertir eje Y del ratón"}},
    {"help.invert_y",
     {"Direct aim ignores the game's Camera Invert option, so use this one.",
      "La visée directe ignore l'option d'inversion de la caméra du jeu" NB ": utilisez celle-ci.",
      "Direktes Zielen ignoriert die Kamera-Umkehrung des Spiels, daher diese verwenden.",
      "La mira diretta ignora l'inversione della telecamera del gioco: usa questa.",
      "El apuntado directo ignora la opción de invertir cámara del juego: usa esta."}},
    {"row.aim_assist", {"Aim assist with mouse", "Aide à la visée à la souris", "Zielhilfe mit Maus", "Mira assistita col mouse", "Ayuda al apuntado con ratón"}},
    {"help.aim_assist",
     {"Keep the game's aim assist while aiming with the mouse.",
      "Garder l'aide à la visée du jeu avec la souris.", "Die Zielhilfe des Spiels auch mit der Maus behalten.",
      "Mantieni la mira assistita del gioco anche col mouse.",
      "Mantener la ayuda al apuntado del juego con el ratón."}},
    {"row.walk", {"Walk speed", "Vitesse de marche", "Gehgeschwindigkeit", "Velocità camminata", "Velocidad al caminar"}},
    {"help.walk",
     {"How far the Walk key pushes the stick. Running is 100%.",
      "Jusqu'où la touche Marcher pousse le stick. La course correspond à 100" NB "%.",
      "Wie weit die Gehen-Taste den Stick drückt. Laufen ist 100 %.",
      "Quanto il tasto Cammina spinge lo stick. La corsa è il 100%.",
      "Cuánto empuja el stick la tecla Caminar. Correr es el 100 %."}},
    {"row.shift", {"Shift key", "Touche Maj", "Umschalttaste", "Tasto Maiusc", "Tecla Mayús"}},
    {"row.ctrl", {"Ctrl key", "Touche Ctrl", "Strg-Taste", "Tasto Ctrl", "Tecla Ctrl"}},
    {"row.alt", {"Alt key", "Touche Alt", "Alt-Taste", "Tasto Alt", "Tecla Alt"}},
    {"help.modifier",
     {"The action this modifier key does. Modifier keys alone cannot be set on the Key bindings page.",
      "L'action de cette touche de modification, qui ne peut pas être affectée seule dans la page Touches.",
      "Die Aktion dieser Sondertaste. Sondertasten allein lassen sich unter Tastenbelegung nicht setzen.",
      "L'azione di questo tasto modificatore, che da solo non si può assegnare nella pagina Tasti.",
      "La acción de esta tecla modificadora, que sola no se puede asignar en la página Teclas."}},
    {"row.prompt_icons", {"Keys in button prompts", "Touches dans les indications", "Tasten in Tastenhinweisen", "Tasti nei suggerimenti", "Teclas en las indicaciones"}},
    {"help.prompt_icons",
     {"Show keyboard and mouse keys in the game's button prompts while you use them.",
      "Afficher les touches du clavier et de la souris dans les indications du jeu quand vous les utilisez.",
      "Tastatur- und Maustasten in den Tastenhinweisen des Spiels zeigen, während du sie benutzt.",
      "Mostra i tasti di tastiera e mouse nei suggerimenti del gioco mentre li usi.",
      "Mostrar las teclas del teclado y el ratón en las indicaciones del juego mientras los usas."}},
    {"row.vibration", {"Vibration", "Vibration", "Vibration", "Vibrazione", "Vibración"}},
    {"help.vibration",
     {"Controller rumble.", "Vibrations de la manette.", "Vibration des Controllers.",
      "Vibrazione del controller.", "Vibración del mando."}},
    {"row.deadzone_l", {"Left stick dead zone", "Zone morte du stick gauche", "Totzone linker Stick", "Zona morta stick sinistro", "Zona muerta del stick izquierdo"}},
    {"row.deadzone_r", {"Right stick dead zone", "Zone morte du stick droit", "Totzone rechter Stick", "Zona morta stick destro", "Zona muerta del stick derecho"}},
    {"help.deadzone",
     {"Stick movement below this is ignored. Raise it if the stick drifts.",
      "Les mouvements du stick en dessous sont ignorés. Augmentez-la si le stick dérive.",
      "Stickbewegungen darunter werden ignoriert. Erhöhen, wenn der Stick driftet.",
      "I movimenti dello stick sotto questa soglia sono ignorati. Aumentala se lo stick si muove da solo.",
      "Se ignora el movimiento del stick por debajo. Súbela si el stick se mueve solo."}},

    // Key bindings: the actions, in the words of the game's Controller Layout screen
    {"help.binding",
     {"Keys and mouse buttons for this action. Several keys can do the same action.",
      "Touches et boutons de souris de cette action. Plusieurs touches peuvent faire la même action.",
      "Tasten und Maustasten für diese Aktion. Mehrere Tasten können dieselbe Aktion auslösen.",
      "Tasti e pulsanti del mouse per questa azione. Più tasti possono fare la stessa azione.",
      "Teclas y botones del ratón para esta acción. Varias teclas pueden hacer la misma acción."}},
    {"action.a", {"Cover / Accept", "Couvert / Valider", "Deckung / Bestätigen", "Copertura / Conferma", "Cobertura / Aceptar"}},
    {"action.b", {"Change cover / Vault", "Changer de couvert / Sauter", "Deckung wechseln / Überspringen", "Cambia copertura / Scavalca", "Cambiar cobertura / Saltar"}},
    {"action.x", {"Use / Pick up / Melee", "Utiliser / Ramasser / Corps à corps", "Benutzen / Aufheben / Nahkampf", "Usa / Raccogli / Corpo a corpo", "Usar / Recoger / Cuerpo a cuerpo"}},
    {"action.y", {"Point to cover", "Désigner un couvert", "Auf Deckung zeigen", "Indica copertura", "Señalar cobertura"}},
    {"action.lb", {"Sprint", "Sprinter", "Sprinten", "Scatto", "Esprintar"}},
    {"action.rb", {"Reload", "Recharger", "Nachladen", "Ricarica", "Recargar"}},
    {"action.lt", {"Zoom (hold)", "Zoom (maintenir)", "Zoomen (halten)", "Zoom (tieni premuto)", "Zoom (mantener)"}},
    {"action.rt", {"Fire", "Tirer", "Feuern", "Spara", "Disparar"}},
    {"action.l3", {"Crouch in cover", "S'accroupir à couvert", "In Deckung ducken", "Accovacciati in copertura", "Agacharse a cubierto"}},
    {"action.r3", {"Camera position", "Position de la caméra", "Kameraposition", "Posizione telecamera", "Posición de la cámara"}},
    {"action.start", {"Pause", "Pause", "Pause", "Pausa", "Pausa"}},
    {"action.back", {"Menu back", "Retour (menu)", "Menü zurück", "Indietro (menu)", "Atrás (menú)"}},
    {"action.dpad_up", {"Upgrade / Menu up", "Amélioration / Menu haut", "Verbesserung / Menü hoch", "Potenziamento / Menu su", "Mejora / Menú arriba"}},
    {"action.dpad_down", {"Upgrade / Menu down", "Amélioration / Menu bas", "Verbesserung / Menü runter", "Potenziamento / Menu giù", "Mejora / Menú abajo"}},
    {"action.dpad_left", {"Weapon / Menu left", "Arme / Menu gauche", "Waffe / Menü links", "Arma / Menu sinistra", "Arma / Menú izquierda"}},
    {"action.dpad_right", {"Weapon / Menu right", "Arme / Menu droite", "Waffe / Menü rechts", "Arma / Menu destra", "Arma / Menú derecha"}},
    {"action.move_forward", {"Move forward", "Avancer", "Vorwärts", "Avanti", "Avanzar"}},
    {"action.move_back", {"Move back", "Reculer", "Rückwärts", "Indietro", "Retroceder"}},
    {"action.move_left", {"Move left", "Aller à gauche", "Nach links", "Sinistra", "Izquierda"}},
    {"action.move_right", {"Move right", "Aller à droite", "Nach rechts", "Destra", "Derecha"}},
    {"action.walk", {"Walk (hold)", "Marcher (maintenir)", "Gehen (halten)", "Cammina (tieni premuto)", "Caminar (mantener)"}},

    // Game
    {"row.language", {"Language", "Langue", "Sprache", "Lingua", "Idioma"}},
    {"help.language",
     {"The language of the game's text.", "La langue des textes du jeu.", "Die Sprache der Spieltexte.",
      "La lingua dei testi del gioco.", "El idioma de los textos del juego."}},
    {"row.skip_intro", {"Skip intro movies", "Passer les vidéos d'intro", "Intro-Videos überspringen", "Salta i video introduttivi", "Saltar vídeos de introducción"}},
    {"help.skip_intro",
     {"Start straight at the title screen, without the logo movies.",
      "Démarrer directement à l'écran titre, sans les vidéos des logos.",
      "Direkt im Titelbildschirm starten, ohne Logo-Videos.",
      "Avvia direttamente dalla schermata del titolo, senza i video dei loghi.",
      "Empezar directamente en la pantalla de título, sin los vídeos de logotipos."}},
    {"row.skippable", {"Skippable cutscenes", "Cinématiques passables", "Überspringbare Zwischensequenzen", "Filmati saltabili", "Cinemáticas omitibles"}},
    {"help.skippable",
     {"In a cutscene press START, then Y to skip it. Off keeps the original rules.",
      "Pendant une cinématique, appuyez sur START puis Y pour la passer. Désactivé garde les règles d'origine.",
      "In einer Zwischensequenz START, dann Y drücken, um sie zu überspringen. Aus behält die Originalregeln.",
      "Durante un filmato premi START, poi Y per saltarlo. No mantiene le regole originali.",
      "En una cinemática pulsa START y luego Y para omitirla. No mantiene las reglas originales."}},
    {"row.faster_loads", {"Faster level loads", "Chargements plus rapides", "Schnellere Ladezeiten", "Caricamenti più rapidi", "Cargas más rápidas"}},
    {"help.faster_loads",
     {"Drop the 2 second minimum the game holds every loading screen.",
      "Supprime le minimum de 2 secondes de chaque écran de chargement.",
      "Entfernt die 2 Sekunden Mindestdauer jedes Ladebildschirms.",
      "Elimina il minimo di 2 secondi di ogni schermata di caricamento.",
      "Quita el mínimo de 2 segundos de cada pantalla de carga."}},
    {"row.faster_saves", {"Faster saves", "Sauvegardes plus rapides", "Schnelleres Speichern", "Salvataggi più rapidi", "Guardado más rápido"}},
    {"help.faster_saves",
     {"Drop the 1 second the saving message stays after the save is done.",
      "Supprime la seconde pendant laquelle le message de sauvegarde reste affiché.",
      "Entfernt die Sekunde, die die Speichermeldung nach dem Speichern bleibt.",
      "Elimina il secondo in cui il messaggio di salvataggio resta a schermo.",
      "Quita el segundo que el mensaje de guardado sigue en pantalla."}},
    {"row.pause_focus", {"Pause in the background", "Pause en arrière-plan", "Pause im Hintergrund", "Pausa in background", "Pausa en segundo plano"}},
    {"help.pause_focus",
     {"Opens the pause menu when you switch to another window during play.",
      "Ouvre le menu pause quand vous passez à une autre fenêtre en jeu.",
      "Öffnet das Pausenmenü, wenn du während des Spiels in ein anderes Fenster wechselst.",
      "Apre il menu di pausa quando passi a un'altra finestra durante il gioco.",
      "Abre el menú de pausa cuando cambias a otra ventana mientras juegas."}},
    {"row.mute_focus", {"Mute in the background", "Muet en arrière-plan", "Stumm im Hintergrund", "Muto in background", "Silenciar en segundo plano"}},
    {"help.mute_focus",
     {"No sound while another window has focus.", "Pas de son quand une autre fenêtre est active.",
      "Kein Ton, solange ein anderes Fenster aktiv ist.", "Nessun suono mentre è attiva un'altra finestra.",
      "Sin sonido mientras otra ventana está activa."}},
    {"row.pad_focus", {"Controller in the background", "Manette en arrière-plan", "Controller im Hintergrund", "Controller in background", "Mando en segundo plano"}},
    {"help.pad_focus",
     {"The controller keeps working while another window has focus.",
      "La manette continue de fonctionner quand une autre fenêtre est active.",
      "Der Controller funktioniert weiter, solange ein anderes Fenster aktiv ist.",
      "Il controller continua a funzionare mentre è attiva un'altra finestra.",
      "El mando sigue funcionando mientras otra ventana está activa."}},
    {"row.resume", {"Resume on launch", "Reprendre au lancement", "Beim Start fortsetzen", "Riprendi all'avvio", "Reanudar al iniciar"}},
    {"help.resume",
     {"At start-up, continue from your last checkpoint. Hold Shift or BACK while the game starts to go to the menu instead.",
      "Au démarrage, reprendre au dernier point de contrôle. Maintenez Maj ou BACK pendant le lancement pour aller au menu.",
      "Beim Start am letzten Kontrollpunkt weiterspielen. Halte Umschalt oder BACK beim Start gedrückt, um ins Menü zu gehen.",
      "All'avvio, riprendi dall'ultimo checkpoint. Tieni premuto Maiusc o BACK durante l'avvio per andare al menu.",
      "Al iniciar, continuar desde el último punto de control. Mantén Mayús o BACK al iniciar para ir al menú."}},
    {"row.quit_items", {"Quit items in menus", "Options Quitter dans les menus", "Beenden in den Menüs", "Voci Esci nei menu", "Opciones de salir en los menús"}},
    {"help.quit_items",
     {"Quit Game in the main menu and Quit to Desktop in the pause menu.",
      "Quitter le jeu dans le menu principal et Quitter vers le bureau dans le menu pause.",
      "„Spiel beenden“ im Hauptmenü und im Pausenmenü.",
      "Esci dal gioco nel menu principale ed Esci al desktop nel menu di pausa.",
      "Salir del juego en el menú principal y Salir al escritorio en el menú de pausa."}},
    {"row.reset_page", {"Reset this page", "Rétablir cette page", "Diese Seite zurücksetzen", "Ripristina questa pagina", "Restablecer esta página"}},
    {"help.reset_page",
     {"Every setting on this page back to its default.",
      "Remet chaque réglage de cette page à sa valeur par défaut.",
      "Setzt jede Einstellung dieser Seite auf Standard zurück.",
      "Riporta ogni impostazione di questa pagina al valore predefinito.",
      "Devuelve cada ajuste de esta página a su valor predeterminado."}},
    {"row.reset_all", {"Reset all PC settings", "Rétablir tous les paramètres PC", "Alle PC-Einstellungen zurücksetzen", "Ripristina tutte le impostazioni PC", "Restablecer todos los ajustes de PC"}},
    {"help.reset_all",
     {"Every PC setting back to its default. The game's own options are not changed.",
      "Remet tous les paramètres PC par défaut. Les options du jeu ne changent pas.",
      "Setzt alle PC-Einstellungen zurück. Die Optionen des Spiels bleiben.",
      "Riporta tutte le impostazioni PC ai valori predefiniti. Le opzioni del gioco non cambiano.",
      "Devuelve todos los ajustes de PC a sus valores predeterminados. Las opciones del juego no cambian."}},

    // Updates
    {"row.check_updates", {"Check for updates", "Rechercher les mises à jour", "Nach Updates suchen", "Cerca aggiornamenti", "Buscar actualizaciones"}},
    {"help.check_updates",
     {"Check GitHub for a new version when the game starts. Only GitHub is contacted.",
      "Vérifie sur GitHub au lancement si une nouvelle version existe. Seul GitHub est contacté.",
      "Beim Start auf GitHub nach einer neuen Version suchen. Nur GitHub wird kontaktiert.",
      "All'avvio cerca su GitHub una nuova versione. Viene contattato solo GitHub.",
      "Busca en GitHub una nueva versión al iniciar el juego. Solo se contacta con GitHub."}},
    {"row.channel", {"Update channel", "Canal de mise à jour", "Update-Kanal", "Canale aggiornamenti", "Canal de actualizaciones"}},
    {"help.channel",
     {"Stable releases only, or beta test versions too.", "Versions stables uniquement, ou aussi les versions bêta.",
      "Nur stabile Versionen oder auch Betaversionen.", "Solo versioni stabili, o anche le beta.",
      "Solo versiones estables, o también las beta."}},
    {"row.interval", {"Time between checks", "Délai entre les vérifications", "Zeit zwischen Prüfungen", "Intervallo tra i controlli", "Tiempo entre comprobaciones"}},
    {"help.interval",
     {"Hours to wait before checking again.", "Heures d'attente avant une nouvelle vérification.",
      "Stunden bis zur nächsten Prüfung.", "Ore di attesa prima di un nuovo controllo.",
      "Horas de espera antes de volver a comprobar."}},
    {"row.keep_previous", {"Keep the previous version", "Garder la version précédente", "Vorherige Version behalten", "Mantieni la versione precedente", "Conservar la versión anterior"}},
    {"help.keep_previous",
     {"Keep the previous version after an update, so it can be rolled back.",
      "Garde la version précédente après une mise à jour, pour pouvoir y revenir.",
      "Behält nach einem Update die vorherige Version, um zurückkehren zu können.",
      "Mantiene la versione precedente dopo un aggiornamento, per poterci tornare.",
      "Conserva la versión anterior tras actualizar, para poder volver a ella."}},
    {"row.rollback", {"Roll back to the previous version", "Revenir à la version précédente", "Zur vorherigen Version zurück", "Torna alla versione precedente", "Volver a la versión anterior"}},
    {"help.rollback",
     {"Goes back to the version before the last update at the next start.",
      "Revient à la version d'avant la dernière mise à jour au prochain lancement.",
      "Kehrt beim nächsten Start zur Version vor dem letzten Update zurück.",
      "Al prossimo avvio torna alla versione precedente all'ultimo aggiornamento.",
      "Vuelve a la versión anterior a la última actualización en el próximo inicio."}},
    {"row.verify", {"Verify game files", "Vérifier les fichiers du jeu", "Spieldateien überprüfen", "Verifica file di gioco", "Verificar archivos del juego"}},
    {"help.verify",
     {"Checks every game file at the next start. On a hard disk this can take a few minutes.",
      "Vérifie chaque fichier du jeu au prochain lancement. Sur un disque dur, cela peut prendre quelques minutes.",
      "Prüft beim nächsten Start jede Spieldatei. Auf einer Festplatte kann das einige Minuten dauern.",
      "Controlla ogni file del gioco al prossimo avvio. Su un disco rigido può richiedere qualche minuto.",
      "Comprueba cada archivo del juego en el próximo inicio. En un disco duro puede tardar unos minutos."}},
    {"row.wizard", {"Open the install wizard", "Ouvrir l'assistant d'installation", "Installationsassistent öffnen", "Apri l'installazione guidata", "Abrir el asistente de instalación"}},
    {"help.wizard",
     {"To change where the game files are, reinstall or repair, at the next start.",
      "Pour changer l'emplacement des fichiers du jeu, réinstaller ou réparer, au prochain lancement.",
      "Um beim nächsten Start den Ort der Spieldateien zu ändern, neu zu installieren oder zu reparieren.",
      "Per cambiare la posizione dei file, reinstallare o riparare, al prossimo avvio.",
      "Para cambiar la ubicación de los archivos, reinstalar o reparar, en el próximo inicio."}},
    {"help.locked",
     {"Set on the command line. It cannot be changed here.",
      "Défini en ligne de commande. Non modifiable ici.",
      "Über die Befehlszeile festgelegt. Hier nicht änderbar.",
      "Impostato da riga di comando. Non modificabile qui.",
      "Fijado por la línea de comandos. No se puede cambiar aquí."}},

    // Key names that players expect in their language; other keys show their keycap text.
    {"key.Space", {"Space", "Espace", "Leertaste", "Spazio", "Espacio"}},
    {"key.Return", {"Enter", "Entrée", "Eingabe", "Invio", "Intro"}},
    {"key.Escape", {"Esc", "Échap", "Esc", "Esc", "Esc"}},
    {"key.Backspace", {"Backspace", "Retour arrière", "Rücktaste", "Backspace", "Retroceso"}},
    {"key.LMB", {"Left mouse", "Clic gauche", "Linke Maustaste", "Tasto sinistro", "Clic izquierdo"}},
    {"key.RMB", {"Right mouse", "Clic droit", "Rechte Maustaste", "Tasto destro", "Clic derecho"}},
    {"key.MMB", {"Middle mouse", "Clic central", "Mittlere Maustaste", "Tasto centrale", "Clic central"}},
    {"key.WheelUp", {"Wheel up", "Molette haut", "Mausrad hoch", "Rotellina su", "Rueda arriba"}},
    {"key.WheelDown", {"Wheel down", "Molette bas", "Mausrad runter", "Rotellina giù", "Rueda abajo"}},
};

#undef NB

const Text* Find(std::string_view key) {
  for (const Text& text : kTexts) {
    if (text.key == key) {
      return &text;
    }
  }
  return nullptr;
}

}  // namespace

Lang LangFromXLanguage(int xlanguage) {
  switch (xlanguage) {
    case 3:
      return Lang::kGerman;
    case 4:
      return Lang::kFrench;
    case 5:
      return Lang::kSpanish;
    case 6:
      return Lang::kItalian;
    default:
      return Lang::kEnglish;
  }
}

const char* LangCode(Lang lang) {
  constexpr const char* kCodes[] = {"eng", "fre", "ger", "ita", "spa"};
  const size_t index = static_cast<size_t>(lang);
  return index < std::size(kCodes) ? kCodes[index] : "eng";
}

std::string_view Tr(Lang lang, std::string_view key) {
  const Text* text = Find(key);
  if (!text) {
    return key;
  }
  const size_t index = static_cast<size_t>(lang);
  if (index < text->text.size() && !text->text[index].empty()) {
    return text->text[index];
  }
  return text->text[0];
}

bool HasString(std::string_view key) {
  return Find(key) != nullptr;
}

bool IsComplete(std::string_view key) {
  const Text* text = Find(key);
  if (!text) {
    return false;
  }
  for (std::string_view translated : text->text) {
    if (translated.empty()) {
      return false;
    }
  }
  return true;
}

std::vector<std::string_view> StringKeys() {
  std::vector<std::string_view> keys;
  for (const Text& text : kTexts) {
    keys.push_back(text.key);
  }
  return keys;
}

std::string Fill(std::string_view text, std::string_view name, std::string_view value) {
  const std::string token = "{" + std::string(name) + "}";
  std::string out(text);
  for (size_t at = out.find(token); at != std::string::npos; at = out.find(token, at + value.size())) {
    out.replace(at, token.size(), value);
  }
  return out;
}

}  // namespace eatlead
