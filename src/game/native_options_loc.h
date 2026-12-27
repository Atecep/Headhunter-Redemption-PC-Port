#pragma once

#include <cstdint>
#include <cstring>

namespace native_options::loc {

// All 5 original Headhunter: Redemption languages (verified from 0x57A02 / 0x76EC0).
enum class Lang : uint8_t {
    En = 0,
    Fr = 1,
    De = 2,
    It = 3,
    Es = 4,
    Count = 5,
};

// Strings use verified single-byte Latin-1 / Windows-1252 encoding matching the
// original font atlases:
//   - hud:title (0x2E5920): ALL CAPS ONLY + uppercase accents (no a-z, no oe/OE)
//   - hud:main  (0x2E5A10): mixed case + Latin-1 accents (no oe/OE; has \xDF ss)
//   - hud:help  (0x2E5820): ALL CAPS + uppercase accents + button glyph bytes
//                           0x18=Move/Stick, 0x13=A/Confirm, 0x12=B/Back
enum class Str : uint16_t {
    // Panel titles (ALL CAPS for hud:title)
    TitleOptions,
    TitleGame,
    TitleDisplay,
    TitleGraphics,
    TitleMouseKeyboard,
    TitleController,
    TitleKeyBindings,
    TitleButtonBindings,
    TitleConfirm,

    // Root categories & actions
    CatGame,
    CatDisplay,
    CatGraphics,
    CatMouseKeyboard,
    CatController,
    RestoreAllDefaults,
    RestoreDefaults,
    Back,

    // Game items
    Language,
    Subtitles,
    FirstPersonControls,

    // Display items
    DisplayMode,
    AspectRatio,
    Resolution,
    FrameRateLimit,
    VSync,
    FpsCounter,

    // Graphics items
    RenderScale,
    Smaa,
    AnisotropicFiltering,
    CasSharpening,

    // Mouse & Keyboard / Controller items
    LeftStickDeadzone,
    RightStickDeadzone,
    HorizSensitivity,
    VertSensitivity,
    InvertHorizAxis,
    InvertVertAxis,
    Vibration,
    ButtonIcons,
    KeyBindingsMenu,
    ButtonBindingsMenu,

    // Native language names (Latin-1 encoding for hud:main)
    LangEn,
    LangFr,
    LangDe,
    LangIt,
    LangEs,

    // Main Menu Exit Game
    ExitGame,
    ConfirmExitGameMsg,

    // Common values
    ValOn,
    ValOff,
    ValNormal,
    ValInverted,
    ValWindowed,
    ValBorderless,
    ValFullscreen,
    ValAuto,
    ValXbox,
    ValPlayStation,
    ValSmaa,
    ValYes,
    ValNo,
    ValReadOnly,
    ValReset,

    // Confirmation prompts
    ConfirmAllDefaultsMsg,
    ConfirmCatDefaultsMsg,
    ConfirmGameDefaultsMsg,
    ConfirmDisplayDefaultsMsg,
    ConfirmGraphicsDefaultsMsg,
    ConfirmMouseDefaultsMsg,
    ConfirmControllerDefaultsMsg,
    ConfirmKeyBindingsDefaultsMsg,
    ConfirmButtonBindingsDefaultsMsg,
    DisplayRevertNotice,
    RestartLanguageNotice,

    // Binding capture & status feedback
    PressInput,
    BindCancelled,
    BindReset,
    BindBoundToPrefix,
    BindSwappedWithPrefix,

    // Context-sensitive footer help strings (hud:help glyph bytes:
    //   \x18 = Move/Stick, \x13 = A/Select, \x12 = B/Back)
    HelpRoot,
    HelpEdit,
    HelpSubmenu,
    HelpSubmenuPadXbox,
    HelpSubmenuPadPs,
    HelpCaptureKbm,
    HelpCaptureKbmPadXbox,
    HelpCaptureKbmPadPs,
    HelpCaptureCtrl,
    HelpConfirm,

    Count
};

inline constexpr const char* kTable[size_t(Str::Count)][size_t(Lang::Count)] = {
    //                               En                            Fr                                   De                                  It                                  Es
    /* TitleOptions */             {"OPTIONS",                    "OPTIONS",                           "OPTIONEN",                         "OPZIONI",                          "OPCIONES"},
    /* TitleGame */                {"GAME",                       "JEU",                               "SPIEL",                            "GIOCO",                            "JUEGO"},
    /* TitleDisplay */             {"DISPLAY",                    "AFFICHAGE",                         "ANZEIGE",                          "SCHERMO",                          "PANTALLA"},
    /* TitleGraphics */            {"GRAPHICS",                   "GRAPHIQUES",                        "GRAFIK",                           "GRAFICA",                          "GR\xC1""FICOS"},
    /* TitleMouseKeyboard */       {"MOUSE & KEYBOARD",           "SOURIS & CLAVIER",                  "MAUS & TASTATUR",                  "MOUSE E TASTIERA",                 "RAT\xD3""N Y TECLADO"},
    /* TitleController */          {"CONTROLLER",                 "MANETTE",                           "CONTROLLER",                       "CONTROLLER",                       "MANDO"},
    /* TitleKeyBindings */         {"KEY BINDINGS",               "TOUCHES",                           "TASTENBELEGUNG",                   "COMANDI TASTIERA",                 "ASIGNACI\xD3""N DE TECLAS"},
    /* TitleButtonBindings */      {"BUTTON BINDINGS",            "BOUTONS",                           "KNOPFBELEGUNG",                    "COMANDI PULSANTI",                 "ASIGNACI\xD3""N DE BOTONES"},
    /* TitleConfirm */             {"CONFIRM",                    "CONFIRMER",                         "BEST\xC4""TIGEN",                  "CONFERMA",                         "CONFIRMAR"},

    /* CatGame */                  {"Game",                       "Jeu",                               "Spiel",                            "Gioco",                            "Juego"},
    /* CatDisplay */               {"Display",                    "Affichage",                         "Anzeige",                          "Schermo",                          "Pantalla"},
    /* CatGraphics */              {"Graphics",                   "Graphiques",                        "Grafik",                           "Grafica",                          "Gr\xE1""ficos"},
    /* CatMouseKeyboard */         {"Mouse & Keyboard",           "Souris et clavier",                 "Maus & Tastatur",                  "Mouse e tastiera",                 "Rat\xF3""n y teclado"},
    /* CatController */            {"Controller",                 "Manette",                           "Controller",                       "Controller",                       "Mando"},
    /* RestoreAllDefaults */       {"Restore All Defaults",       "Tout r\xE9""initialiser",           "Alle Standards wiederherstellen",  "Ripristina tutto",                 "Restaurar todo"},
    /* RestoreDefaults */          {"Restore Defaults",           "R\xE9""initialiser",                "Standards wiederherstellen",       "Ripristina predefiniti",           "Restaurar valores"},
    /* Back */                     {"Back",                       "Retour",                            "Zur\xFC""ck",                      "Indietro",                         "Atr\xE1""s"},

    /* Language */                 {"Language",                   "Langue",                            "Sprache",                          "Lingua",                           "Idioma"},
    /* Subtitles */                {"Subtitles",                  "Sous-titres",                       "Untertitel",                       "Sottotitoli",                      "Subt\xED""tulos"},
    /* FirstPersonControls */      {"First-Person Controls",      "Commandes 1re pers.",               "Ego-Perspektive",                  "Comandi 1a pers.",                 "Controles 1a pers."},

    /* DisplayMode */              {"Display Mode",               "Mode d'affichage",                  "Anzeigemodus",                     "Modalit\xE0 schermo",              "Modo de pantalla"},
    /* AspectRatio */              {"Aspect Ratio",               "Format d'image",                    "Seitenverh\xE4""ltnis",            "Proporzioni",                      "Relaci\xF3""n de aspecto"},
    /* Resolution */               {"Resolution",                 "R\xE9""solution",                   "Aufl\xF6""sung",                   "Risoluzione",                      "Resoluci\xF3""n"},
    /* FrameRateLimit */           {"Frame Rate Limit",           "Limite FPS",                        "Bildrate-Limit",                   "Limite FPS",                       "L\xED""mite de FPS"},
    /* VSync */                    {"VSync",                      "Synchro verticale",                 "VSync",                            "VSync",                            "VSync"},
    /* FpsCounter */               {"FPS Counter",                "Compteur FPS",                      "FPS-Anzeige",                      "Contatore FPS",                    "Contador de FPS"},

    /* RenderScale */              {"Render Scale",               "\xC9""chelle de rendu",             "Renderskalierung",                 "Scala di rendering",               "Escala de renderizado"},
    /* Smaa */                     {"SMAA",                       "SMAA",                              "SMAA",                             "SMAA",                             "SMAA"},
    /* AnisotropicFiltering */     {"Anisotropic Filtering",      "Filtrage anisotrope",               "Anisotrope Filterung",             "Filtro anisotropico",              "Filtrado anisotr\xF3""pico"},
    /* CasSharpening */            {"CAS Sharpening",             "Nettet\xE9 CAS",                    "CAS-Sch\xE4""rfe",                 "Nitidezza CAS",                    "Nitidez CAS"},

    /* LeftStickDeadzone */        {"Left Stick Deadzone",        "Zone morte stick G",                "Linker Stick Totzone",             "Zona morta levetta S",             "Zona muerta stick I"},
    /* RightStickDeadzone */       {"Right Stick Deadzone",       "Zone morte stick D",                "Rechter Stick Totzone",            "Zona morta levetta D",             "Zona muerta stick D"},
    /* HorizSensitivity */         {"Horizontal Sensitivity",     "Sensibilit\xE9 horiz.",             "Horizontale Empfindl.",            "Sensibilit\xE0 orizz.",            "Sensibilidad horiz."},
    /* VertSensitivity */          {"Vertical Sensitivity",       "Sensibilit\xE9 vert.",              "Vertikale Empfindl.",              "Sensibilit\xE0 vert.",             "Sensibilidad vert."},
    /* InvertHorizAxis */          {"Invert Horizontal Axis",     "Inverser axe horiz.",               "Horizontale umkehren",             "Inverti asse orizz.",              "Invertir eje horiz."},
    /* InvertVertAxis */           {"Invert Vertical Axis",       "Inverser axe vert.",                "Vertikale umkehren",               "Inverti asse vert.",               "Invertir eje vert."},
    /* Vibration */                {"Vibration",                  "Vibration",                         "Vibration",                        "Vibrazione",                       "Vibraci\xF3""n"},
    /* ButtonIcons */              {"Button Icons",               "Ic\xF4""nes de boutons",            "Tastensymbole",                    "Icone pulsanti",                   "Iconos de botones"},
    /* KeyBindingsMenu */          {"Key Bindings...",            "Touches...",                        "Tastenbelegung...",                "Comandi tastiera...",              "Asignaci\xF3""n de teclas..."},
    /* ButtonBindingsMenu */       {"Button Bindings...",         "Boutons...",                        "Knopfbelegung...",                 "Comandi pulsanti...",              "Asignaci\xF3""n de botones..."},

    /* LangEn */                   {"English",                    "English",                           "English",                          "English",                          "English"},
    /* LangFr */                   {"Fran\xE7""ais",              "Fran\xE7""ais",                     "Fran\xE7""ais",                    "Fran\xE7""ais",                    "Fran\xE7""ais"},
    /* LangDe */                   {"Deutsch",                    "Deutsch",                           "Deutsch",                          "Deutsch",                          "Deutsch"},
    /* LangIt */                   {"Italiano",                   "Italiano",                          "Italiano",                         "Italiano",                         "Italiano"},
    /* LangEs */                   {"Espa\xF1""ol",               "Espa\xF1""ol",                      "Espa\xF1""ol",                     "Espa\xF1""ol",                     "Espa\xF1""ol"},

    /* ExitGame */                 {"Exit Game",                  "Quitter le jeu",                    "Spiel beenden",                    "Esci dal gioco",                   "Salir del juego"},
    /* ConfirmExitGameMsg */       {"Exit Headhunter: Redemption?", "Quitter Headhunter : Redemption ?", "Headhunter: Redemption beenden?", "Uscire da Headhunter: Redemption?", "\xBFSalir de Headhunter: Redemption?"},

    /* ValOn */                    {"On",                         "Oui",                               "Ein",                              "S\xEC",                            "S\xED"},
    /* ValOff */                   {"Off",                        "Non",                               "Aus",                              "No",                               "No"},
    /* ValNormal */                {"Normal",                     "Normal",                            "Normal",                           "Normale",                          "Normal"},
    /* ValInverted */              {"Inverted",                   "Invers\xE9",                        "Invertiert",                       "Invertito",                        "Invertido"},
    /* ValWindowed */              {"Windowed",                   "Fen\xEA""tr\xE9",                   "Fenster",                          "Finestra",                         "Ventana"},
    /* ValBorderless */            {"Borderless",                 "Sans bordure",                      "Randlos",                          "Senza bordi",                      "Sin bordes"},
    /* ValFullscreen */            {"Fullscreen",                 "Plein \xE9""cran",                  "Vollbild",                         "Schermo intero",                   "Pantalla completa"},
    /* ValAuto */                  {"Auto",                       "Auto",                              "Auto",                             "Auto",                             "Auto"},
    /* ValXbox */                  {"Xbox",                       "Xbox",                              "Xbox",                             "Xbox",                             "Xbox"},
    /* ValPlayStation */           {"PlayStation",                "PlayStation",                       "PlayStation",                      "PlayStation",                      "PlayStation"},
    /* ValSmaa */                  {"SMAA",                       "SMAA",                              "SMAA",                             "SMAA",                             "SMAA"},
    /* ValYes */                   {"Yes",                        "Oui",                               "Ja",                               "S\xEC",                            "S\xED"},
    /* ValNo */                    {"No",                         "Non",                               "Nein",                             "No",                               "No"},
    /* ValReadOnly */              {"PREVIEW",                    "APER\xC7""U",                       "VORSCHAU",                         "ANTEPRIMA",                        "VISTA PREVIA"},
    /* ValReset */                 {"Reset",                      "R\xE9""init.",                      "Reset",                            "Reset",                            "Reset"},

    /* ConfirmAllDefaultsMsg */    {"Restore all default settings?", "R\xE9""initialiser tous les r\xE9""glages ?", "Alle Standardwerte wiederherstellen?", "Ripristinare tutte le impostazioni?", "\xBFRestaurar todos los ajustes?"},
    /* ConfirmCatDefaultsMsg */    {"Restore default settings?",  "R\xE9""initialiser cette section ?", "Standardwerte dieser Gruppe?",     "Ripristinare questa sezione?",     "\xBFRestaurar esta secci\xF3""n?"},
    /* ConfirmGameDefaultsMsg */   {"Restore Game defaults?",     "R\xE9""initialiser Jeu ?",           "Spiel-Standards wiederherstellen?", "Ripristinare opzioni Gioco?",      "\xBFRestaurar ajustes de Juego?"},
    /* ConfirmDisplayDefaultsMsg */{"Restore Display defaults?",  "R\xE9""initialiser Affichage ?",     "Anzeige-Standards wiederherstellen?","Ripristinare opzioni Schermo?",    "\xBFRestaurar ajustes de Pantalla?"},
    /* ConfirmGraphicsDefaultsMsg */{"Restore Graphics defaults?","R\xE9""initialiser Graphiques ?",    "Grafik-Standards wiederherstellen?", "Ripristinare opzioni Grafica?",    "\xBFRestaurar ajustes de Gr\xE1""ficos?"},
    /* ConfirmMouseDefaultsMsg */   {"Restore Mouse defaults?",    "R\xE9""initialiser Souris ?",        "Maus-Standards wiederherstellen?",  "Ripristinare opzioni Mouse?",      "\xBFRestaurar ajustes de Rat\xF3""n?"},
    /* ConfirmControllerDefaultsMsg */{"Restore Controller defaults?","R\xE9""initialiser Manette ?",     "Controller-Standards setzen?",      "Ripristinare opzioni Controller?", "\xBFRestaurar ajustes de Mando?"},
    /* ConfirmKeyBindingsDefaultsMsg */{"Restore default key bindings?","R\xE9""initialiser les touches ?", "Tastenbelegung zur\xFC""cksetzen?", "Ripristinare comandi tastiera?",   "\xBFRestaurar teclas?"},
    /* ConfirmButtonBindingsDefaultsMsg */{"Restore default button bindings?","R\xE9""initialiser les boutons ?", "Knopfbelegung zur\xFC""cksetzen?",  "Ripristinare comandi pulsanti?",   "\xBFRestaurar botones?"},
    /* DisplayRevertNotice */      {"Display mode unavailable. Previous settings restored.", "Mode indisponible. R\xE9""glages pr\xE9""c\xE9""dents restaur\xE9""s.", "Modus nicht verf\xFC""gbar. Vorherige Werte aktiv.", "Modalit\xE0 non disponibile. Valori ripristinati.", "Modo no disponible. Valores restaurados."},
    /* RestartLanguageNotice */    {"Restart required to apply language.", "Red\xE9""marrage requis pour la langue.", "Neustart f\xFC""r Sprache erforderlich.", "Riavvio richiesto per la lingua.", "Reinicia para aplicar el idioma."},

    /* PressInput */               {"Press input...",             "Appuyez sur une touche...",         "Eingabe dr\xFC""cken...",           "Premi un tasto...",                "Pulsa una entrada..."},
    /* BindCancelled */            {"Binding capture cancelled.", "Capture annul\xE9""e.",               "Belegung abgebrochen.",             "Assegnazione annullata.",          "Asignaci\xF3""n cancelada."},
    /* BindReset */                {"Binding reset to default.",  "Touche r\xE9""initialis\xE9""e.",     "Belegung zur\xFC""ckgesetzt.",      "Comando ripristinato.",            "Asignaci\xF3""n restaurada."},
    /* BindBoundToPrefix */        {"Bound to ",                  "Li\xE9 \xE0 ",                        "Belegt mit ",                       "Assegnato a ",                     "Asignado a "},
    /* BindSwappedWithPrefix */    {"Swapped with ",              "\xC9""chang\xE9 avec ",               "Getauscht mit ",                    "Scambiato con ",                   "Intercambiado con "},

    /* HelpRoot */                 {"\x18 MOVE  \x13 SELECT  \x12 BACK",
                                    "\x18 D\xC9""PL.  \x13 CHOISIR  \x12 RETOUR",
                                    "\x18 W\xC4""HLEN  \x13 OK  \x12 ZUR\xDC""CK",
                                    "\x18 MUOVI  \x13 SCEGLI  \x12 INDIETRO",
                                    "\x18 MOVER  \x13 ELEGIR  \x12 ATR\xC1""S"},
    /* HelpEdit */                 {"\x18 MOVE  L/R CHANGE  \x12 BACK",
                                    "\x18 D\xC9""PL.  G/D CHANGER  \x12 RETOUR",
                                    "\x18 W\xC4""HLEN  L/R \xC4""NDERN  \x12 ZUR\xDC""CK",
                                    "\x18 MUOVI  S/D CAMBIA  \x12 INDIETRO",
                                    "\x18 MOVER  I/D CAMBIAR  \x12 ATR\xC1""S"},
    /* HelpSubmenu */              {"\x13 BIND  BKSP RESET  \x12 BACK",
                                    "\x13 LIER  SUPPR R\xC9""INIT.  \x12 RETOUR",
                                    "\x13 BELEGEN  ENTF RESET  \x12 ZUR\xDC""CK",
                                    "\x13 LEGA  CANC RESET  \x12 INDIETRO",
                                    "\x13 ASIGNAR  SUPR RESET  \x12 ATR\xC1""S"},
    /* HelpSubmenuPadXbox */       {"\x13 BIND  X RESET  \x12 BACK",
                                    "\x13 LIER  X R\xC9""INIT.  \x12 RETOUR",
                                    "\x13 BELEGEN  X RESET  \x12 ZUR\xDC""CK",
                                    "\x13 LEGA  X RESET  \x12 INDIETRO",
                                    "\x13 ASIGNAR  X RESET  \x12 ATR\xC1""S"},
    /* HelpSubmenuPadPs */         {"\x13 BIND  SQR RESET  \x12 BACK",
                                    "\x13 LIER  CARR\xC9 R\xC9""INIT.  \x12 RETOUR",
                                    "\x13 BELEGEN  VIERECK RESET  \x12 ZUR\xDC""CK",
                                    "\x13 LEGA  QUADR. RESET  \x12 INDIETRO",
                                    "\x13 ASIGNAR  CUAD. RESET  \x12 ATR\xC1""S"},
    /* HelpCaptureKbm */           {"PRESS KEY/MOUSE  ESC CANCEL",
                                    "TOUCHE/SOURIS  ESC ANNULER",
                                    "TASTE/MAUS  ESC ABBR.",
                                    "TASTO/MOUSE  ESC ANNULLA",
                                    "TECLA/RAT\xD3""N  ESC CANCELAR"},
    /* HelpCaptureKbmPadXbox */    {"PRESS KEY/MOUSE  B/ESC CANCEL",
                                    "TOUCHE/SOURIS  B/ESC ANNULER",
                                    "TASTE/MAUS  B/ESC ABBR.",
                                    "TASTO/MOUSE  B/ESC ANNULLA",
                                    "TECLA/RAT\xD3""N  B/ESC CANCELAR"},
    /* HelpCaptureKbmPadPs */      {"PRESS KEY/MOUSE  O/ESC CANCEL",
                                    "TOUCHE/SOURIS  O/ESC ANNULER",
                                    "TASTE/MAUS  O/ESC ABBR.",
                                    "TASTO/MOUSE  O/ESC ANNULLA",
                                    "TECLA/RAT\xD3""N  O/ESC CANCELAR"},
    /* HelpCaptureCtrl */          {"PRESS BUTTON  WAIT 5S OR ESC CANCEL",
                                    "BOUTON  5S OU ESC POUR ANNULER",
                                    "TASTE  5S ODER ESC ZUM ABBR.",
                                    "PULSANTE  5S O ESC ANNULLA",
                                    "BOT\xD3""N  5S O ESC CANCELAR"},
    /* HelpConfirm */              {"\x18 MOVE  \x13 CONFIRM  \x12 CANCEL",
                                    "\x18 D\xC9""PL.  \x13 VALIDER  \x12 ANNULER",
                                    "\x18 W\xC4""HLEN  \x13 BEST\xC4""T.  \x12 ABBR.",
                                    "\x18 MUOVI  \x13 CONFERMA  \x12 ANNULLA",
                                    "\x18 MOVER  \x13 CONFIRMAR  \x12 CANCELAR"},
};

inline Lang DetectLang(const uint8_t* base, uint32_t locObj) {
    if (base && locObj) {
        const char* s = reinterpret_cast<const char*>(base + locObj + 0x04);
        if (s[0] == 'f' && s[1] == 'r' && s[2] == '\0') return Lang::Fr;
        if (s[0] == 'd' && s[1] == 'e' && s[2] == '\0') return Lang::De;
        if (s[0] == 'i' && s[1] == 't' && s[2] == '\0') return Lang::It;
        if (s[0] == 'e' && s[1] == 's' && s[2] == '\0') return Lang::Es;
    }
    return Lang::En;
}

inline const char* Get(Str id, Lang lang) {
    const size_t i = size_t(id);
    const size_t l = size_t(lang);
    if (i >= size_t(Str::Count)) return "";
    if (l >= size_t(Lang::Count)) return kTable[i][0];
    return kTable[i][l];
}

// Convert UTF-8 ASCII/Latin-1 text (if any host string contains UTF-8) to Latin-1.
// Pure ASCII/Latin-1 strings pass through unchanged.
inline const char* LangCode(Lang lang) {
    switch (lang) {
    case Lang::Fr: return "fr";
    case Lang::De: return "de";
    case Lang::It: return "it";
    case Lang::Es: return "es";
    default:       return "en";
    }
}

}  // namespace native_options::loc
