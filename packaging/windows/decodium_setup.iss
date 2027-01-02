; Decodium Installer Script per Inno Setup 6.x
; Pensato per essere pilotato sia localmente sia da GitHub Actions.

#ifndef AppName
  #define AppName "Decodium"
#endif
#ifndef AppVersion
  #error AppVersion must be supplied from fork_release_version.txt
#endif
#ifndef AppPublisher
  #define AppPublisher "IU8LMC"
#endif
#ifndef AppExeName
  #define AppExeName "decodium.exe"
#endif
#ifndef BuildDir
  #define BuildDir "..\..\build_ucrt64"
#endif
#ifndef SourceRoot
  #define SourceRoot "..\.."
#endif
#ifndef OutputDir
  #define OutputDir ".\output"
#endif
#ifndef OutputBaseFilename
  #define OutputBaseFilename "Decodium_" + AppVersion + "_Setup_x64"
#endif

[Setup]
AppId={{D3C0D1A4-4000-4A10-8C64-6F7C3A6F4000}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL=https://github.com/iu8lmc/Decodium-4.0-Core-Shannon
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
AllowNoIcons=yes
OutputDir={#OutputDir}
OutputBaseFilename={#OutputBaseFilename}
SetupIconFile={#SourceRoot}\icons\windows-icons\decodium.ico
WizardImageFile=compiler:WizClassicImage-IS.bmp
WizardSmallImageFile=compiler:WizClassicSmallImage-IS.bmp
Compression=lzma2/ultra64
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Qt 6 (6.11/6.12) supporta Windows 10 dalla 1809 (build 17763) in poi: su Windows 7/8/8.1 e sulle
; build 10 piu' vecchie non parte, quindi l'installer lo dice subito invece di installare un
; programma che non si avvia.
MinVersion=10.0.17763
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
UninstallDisplayIcon={app}\{#AppExeName}
; 1.0.491 — FIX errore uninstaller "file in uso": senza questo Inno non chiudeva
; Decodium (ne' i suoi processi Qt / DLL / cache in uso) prima di rimuovere i file,
; e la disinstallazione (e l'auto-disinstallazione a ogni update) falliva con
; l'errore di rimozione. Il Restart Manager di Windows ora chiude l'app in modo
; pulito (e la force-killa se e' bloccata/freezata) prima di install e uninstall.
CloseApplications=yes
RestartApplications=no
ShowLanguageDialog=auto
; 1.0.504 — segnalazione di un utente inglese ("the install gui is mostly in
; italian"): l'installer deve seguire la lingua dell'interfaccia di Windows.
; Esplicito il metodo di rilevamento invece di affidarmi al valore implicito, e
; se il rilevamento non aggancia si ripiega sulla PRIMA voce di [Languages],
; che ora e' l'inglese (prima era l'italiano: da qui l'installer in italiano
; per chiunque non fosse italiano).
LanguageDetectionMethod=uilanguage
WizardStyle=modern
LicenseFile={#SourceRoot}\COPYING

[Languages]
; 1.0.430 — tutte le 13 lingue supportate dall'app Decodium (translations/decodium_*.ts).
; Le ultime 3 (cinese sempl./trad., lettone) non sono nel set ufficiale di Inno: i .isl
; sono inclusi nel repo sotto packaging\windows\languages\ (UTF-8 con BOM, da jrsoftware/issrc).
; L'ORDINE CONTA: la prima voce e' quella usata quando il rilevamento della
; lingua di Windows non trova corrispondenza. Deve restare l'inglese.
Name: "english";            MessagesFile: "compiler:Default.isl"
Name: "italian";            MessagesFile: "compiler:Languages\Italian.isl"
Name: "dutch";              MessagesFile: "compiler:Languages\Dutch.isl"
Name: "catalan";            MessagesFile: "compiler:Languages\Catalan.isl"
Name: "danish";             MessagesFile: "compiler:Languages\Danish.isl"
Name: "german";             MessagesFile: "compiler:Languages\German.isl"
Name: "spanish";            MessagesFile: "compiler:Languages\Spanish.isl"
Name: "french";             MessagesFile: "compiler:Languages\French.isl"
Name: "hungarian";          MessagesFile: "compiler:Languages\Hungarian.isl"
Name: "japanese";           MessagesFile: "compiler:Languages\Japanese.isl"
Name: "russian";            MessagesFile: "compiler:Languages\Russian.isl"
Name: "chinesesimplified";  MessagesFile: "languages\ChineseSimplified.isl"
Name: "chinesetraditional"; MessagesFile: "languages\ChineseTraditional.isl"
Name: "latvian";            MessagesFile: "languages\Latvian.isl"

[CustomMessages]
; 1.0.571 - pagina della password DecoPort. Le lingue non elencate ricadono
; sull'inglese, che e' il comportamento normale di Inno per i CustomMessages.
english.DecoPortPageTitle=DecoPort security
italian.DecoPortPageTitle=Sicurezza DecoPort
english.DecoPortPageSubtitle=A password protects the radio you put on the network
italian.DecoPortPageSubtitle=Una password protegge la radio che metti in rete
english.DecoPortPageText=DecoPort can publish this radio on the network, so that another computer can listen to it and tune it. Anyone who knows this password can do so: choose one, and use the same on the other computer.%n%nIt is not stored as you type it: Decodium turns it into a key and discards the password.%n%nLeave it empty if you do not want to publish the radio. Without a password the gateway refuses to start.
italian.DecoPortPageText=DecoPort puo' pubblicare questa radio sulla rete, in modo che un altro computer possa ascoltarla e sintonizzarla. Chiunque conosca questa password puo' farlo: scegline una e usa la stessa sull'altro computer.%n%nNon viene salvata come la scrivi: Decodium la trasforma in una chiave e la butta.%n%nLasciala vuota se non vuoi pubblicare la radio. Senza password il gateway si rifiuta di partire.
english.DecoPortPasswordLabel=DecoPort password (leave empty to not publish):
italian.DecoPortPasswordLabel=Password DecoPort (vuota per non pubblicare):
english.DecoPortPasswordConfirmLabel=Repeat the password:
italian.DecoPortPasswordConfirmLabel=Ripeti la password:
english.DecoPortPasswordShort=The password is too short: use at least 8 characters, or leave it empty not to publish the radio.
italian.DecoPortPasswordShort=La password e' troppo corta: usane almeno 8 caratteri, oppure lasciala vuota per non pubblicare la radio.
english.DecoPortPasswordMismatch=The two passwords do not match. Retype them: the password is not shown as you type, so a typo would leave the radio unreachable.
italian.DecoPortPasswordMismatch=Le due password non coincidono. Riscrivile: la password non si vede mentre la digiti, quindi un errore di battitura renderebbe la radio irraggiungibile.

; 1.0.663 - Decolink: radio in rete tramite il server Decolink, scaricabile dal
; repository iu8lmc/Decolink. Le lingue non elencate ricadono sull'inglese.
english.DecolinkPageTitle=Decolink - your radio over the internet
italian.DecolinkPageTitle=Decolink - la tua radio via internet
english.DecolinkPageSubtitle=Optional: work your station remotely through the Decolink server
italian.DecolinkPageSubtitle=Facoltativo: usa la tua stazione da remoto tramite il server Decolink
english.DecolinkPageText=Decolink connects the radio of this computer to the Decolink server, so that you, and the people you authorise, can listen to it and tune it from another computer or from Decodium Mobile.%n%nDecolink is a separate program by the same author. It is downloaded from github.com/iu8lmc/Decolink (about 60 MB), checked against its published checksum, and installed with its own installer once Decodium is in place. You can also get it later from that address.
italian.DecolinkPageText=Decolink collega la radio di questo computer al server Decolink, cosi' che tu, e le persone che autorizzi, possiate ascoltarla e sintonizzarla da un altro computer o da Decodium Mobile.%n%nDecolink e' un programma a parte dello stesso autore. Viene scaricato da github.com/iu8lmc/Decolink (circa 60 MB), controllato contro il suo checksum pubblicato, e installato col suo installer dopo Decodium. Puoi anche prenderlo piu' tardi da quell'indirizzo.
english.DecolinkYes=Download and install Decolink after Decodium
italian.DecolinkYes=Scarica e installa Decolink dopo Decodium
english.DecolinkNo=Not now
italian.DecolinkNo=Non adesso
english.DecolinkDownloadFailed=Decolink could not be downloaded:%n%n%1%n%nDecodium is installed anyway. You can get Decolink later from https://github.com/iu8lmc/Decolink/releases
italian.DecolinkDownloadFailed=Non sono riuscito a scaricare Decolink:%n%n%1%n%nDecodium viene installato comunque. Puoi prendere Decolink piu' tardi da https://github.com/iu8lmc/Decolink/releases
english.DecolinkInstallFailed=The Decolink installer could not be started. You can run it later from https://github.com/iu8lmc/Decolink/releases
italian.DecolinkInstallFailed=Non sono riuscito ad avviare l'installer di Decolink. Puoi lanciarlo piu' tardi da https://github.com/iu8lmc/Decolink/releases

; 1.0.430 — messaggi del riavvio post-installazione, tradotti in tutte le lingue
; dell'app. RebootPrompt = avviso/domanda (MsgBox); RebootCountdown = testo mostrato
; da Windows durante il conto alla rovescia di shutdown.exe. Vedi [Code]/CurStepChanged.
english.RebootPrompt=Decodium was updated successfully.%n%nFor best performance it is STRONGLY RECOMMENDED to restart your computer now: audio, CAT and caches always start clean and you avoid malfunctions after the update.%n%nDo you want to restart now? (recommended)
italian.RebootPrompt=Decodium è stato aggiornato con successo.%n%nPer un funzionamento ottimale si CONSIGLIA VIVAMENTE di riavviare ora il computer: audio, CAT e cache ripartono sempre puliti e si evitano malfunzionamenti dopo l'aggiornamento.%n%nVuoi riavviare adesso? (consigliato)
catalan.RebootPrompt=Decodium s'ha actualitzat correctament.%n%nPer a un funcionament òptim es RECOMANA ENCARIDAMENT reiniciar ara l'ordinador: l'àudio, el CAT i les memòries cau sempre s'inicien netes i s'eviten errades després de l'actualització.%n%nVoleu reiniciar ara? (recomanat)
danish.RebootPrompt=Decodium blev opdateret.%n%nFor at opnå den bedste ydeevne ANBEFALES det KRAFTIGT at genstarte computeren nu: lyd, CAT og cache starter altid rene, og du undgår fejl efter opdateringen.%n%nVil du genstarte nu? (anbefales)
german.RebootPrompt=Decodium wurde erfolgreich aktualisiert.%n%nFür eine optimale Funktion wird DRINGEND EMPFOHLEN, den Computer jetzt neu zu starten: Audio, CAT und Caches starten immer sauber und Fehlfunktionen nach dem Update werden vermieden.%n%nMöchten Sie jetzt neu starten? (empfohlen)
spanish.RebootPrompt=Decodium se ha actualizado correctamente.%n%nPara un funcionamiento óptimo se RECOMIENDA ENCARECIDAMENTE reiniciar ahora el ordenador: el audio, el CAT y las cachés siempre arrancan limpios y se evitan fallos tras la actualización.%n%n¿Quieres reiniciar ahora? (recomendado)
french.RebootPrompt=Decodium a été mis à jour avec succès.%n%nPour un fonctionnement optimal, il est FORTEMENT RECOMMANDÉ de redémarrer l'ordinateur maintenant : l'audio, le CAT et les caches redémarrent toujours propres et vous évitez les dysfonctionnements après la mise à jour.%n%nVoulez-vous redémarrer maintenant ? (recommandé)
hungarian.RebootPrompt=A Decodium frissítése sikerült.%n%nAz optimális működés érdekében NYOMATÉKOSAN AJÁNLOTT most újraindítani a számítógépet: a hang, a CAT és a gyorsítótárak mindig tisztán indulnak, és elkerülhetők a frissítés utáni hibák.%n%nÚjraindítja most? (ajánlott)
japanese.RebootPrompt=Decodium のアップデートが完了しました。%n%n最適な動作のために、今すぐパソコンを再起動することを強くおすすめします。オーディオ・CAT・キャッシュが常にクリーンな状態で起動し、アップデート後の不具合を防げます。%n%n今すぐ再起動しますか？（推奨）
russian.RebootPrompt=Decodium успешно обновлён.%n%nДля оптимальной работы НАСТОЯТЕЛЬНО РЕКОМЕНДУЕТСЯ перезагрузить компьютер сейчас: звук, CAT и кэш всегда запускаются с чистого состояния, и вы избежите сбоев после обновления.%n%nПерезагрузить сейчас? (рекомендуется)
chinesesimplified.RebootPrompt=Decodium 已成功更新。%n%n为获得最佳性能，强烈建议立即重新启动计算机：音频、CAT 和缓存始终以干净状态启动，可避免更新后出现故障。%n%n现在重新启动吗？（推荐）
chinesetraditional.RebootPrompt=Decodium 已成功更新。%n%n為獲得最佳效能，強烈建議立即重新啟動電腦：音訊、CAT 與快取始終以乾淨狀態啟動，可避免更新後發生故障。%n%n現在重新啟動嗎？（建議）
latvian.RebootPrompt=Decodium tika veiksmīgi atjaunināts.%n%nLai nodrošinātu optimālu darbību, ĻOTI IETEICAMS tagad restartēt datoru: audio, CAT un kešatmiņa vienmēr startē tīri, un jūs izvairīsities no kļūdām pēc atjaunināšanas.%n%nVai restartēt tagad? (ieteicams)
dutch.RebootPrompt=Decodium is succesvol bijgewerkt.%n%nVoor de beste prestaties wordt STERK AANGERADEN om nu de computer opnieuw op te starten: audio, CAT en caches starten altijd schoon en zo voorkomt u storingen na de update.%n%nWilt u nu opnieuw opstarten? (aanbevolen)
english.RebootCountdown=Decodium updated. The PC will restart in 15 seconds. Save your open work.
italian.RebootCountdown=Decodium aggiornato. Il PC verrà riavviato tra 15 secondi. Salva il lavoro aperto.
catalan.RebootCountdown=Decodium actualitzat. L'ordinador es reiniciarà d'aquí a 15 segons. Deseu la feina oberta.
danish.RebootCountdown=Decodium opdateret. Pc'en genstarter om 15 sekunder. Gem dit åbne arbejde.
german.RebootCountdown=Decodium aktualisiert. Der PC wird in 15 Sekunden neu gestartet. Speichern Sie Ihre offene Arbeit.
spanish.RebootCountdown=Decodium actualizado. El PC se reiniciará en 15 segundos. Guarda tu trabajo abierto.
french.RebootCountdown=Decodium mis à jour. Le PC redémarrera dans 15 secondes. Enregistrez votre travail ouvert.
hungarian.RebootCountdown=A Decodium frissítve. A számítógép 15 másodperc múlva újraindul. Mentse a megnyitott munkát.
japanese.RebootCountdown=Decodium を更新しました。15 秒後に PC が再起動します。開いている作業を保存してください。
russian.RebootCountdown=Decodium обновлён. Компьютер перезагрузится через 15 секунд. Сохраните открытую работу.
chinesesimplified.RebootCountdown=Decodium 已更新。计算机将在 15 秒后重新启动。请保存正在进行的工作。
chinesetraditional.RebootCountdown=Decodium 已更新。電腦將在 15 秒後重新啟動。請儲存正在進行的工作。
latvian.RebootCountdown=Decodium atjaunināts. Dators tiks restartēts pēc 15 sekundēm. Saglabājiet atvērto darbu.
dutch.RebootCountdown=Decodium bijgewerkt. De pc wordt over 15 seconden opnieuw opgestart. Sla uw geopende werk op.
; Preserve settings and personal data during uninstall unless the user explicitly
; confirms their removal. NO is the default so a reinstall keeps the user's setup.
english.RemoveDataPrompt=Do you want to delete your Decodium settings and personal data: the QSO log database, caches and logs?%n%nChoose NO to keep your settings and QSO log (recommended if you plan to reinstall Decodium).
italian.RemoveDataPrompt=Vuoi eliminare le impostazioni di Decodium e i tuoi dati personali: database del log QSO, cache e log?%n%nScegli NO per conservare le impostazioni e il log dei QSO (consigliato se pensi di reinstallare Decodium).
catalan.RemoveDataPrompt=Voleu eliminar els paràmetres de Decodium i les vostres dades personals: la base de dades del log de QSO, les memòries cau i els registres?%n%nTrieu NO per conservar els paràmetres i el log de QSO (recomanat si penseu reinstal·lar Decodium).
danish.RemoveDataPrompt=Vil du slette Decodiums indstillinger og dine personlige data: QSO-logdatabasen, cache og logfiler?%n%nVælg NEJ for at beholde indstillingerne og din QSO-log (anbefales, hvis du vil geninstallere Decodium).
german.RemoveDataPrompt=Möchten Sie die Decodium-Einstellungen und Ihre persönlichen Daten löschen: die QSO-Log-Datenbank, Caches und Protokolle?%n%nWählen Sie NEIN, um Ihre Einstellungen und Ihr QSO-Log zu behalten (empfohlen, wenn Sie Decodium neu installieren möchten).
spanish.RemoveDataPrompt=¿Quieres borrar los ajustes de Decodium y tus datos personales: la base de datos del log de QSO, las cachés y los registros?%n%nElige NO para conservar los ajustes y tu log de QSO (recomendado si piensas reinstalar Decodium).
french.RemoveDataPrompt=Voulez-vous supprimer les réglages de Decodium et vos données personnelles : la base de données du log QSO, les caches et les journaux ?%n%nChoisissez NON pour conserver vos réglages et votre log QSO (recommandé si vous prévoyez de réinstaller Decodium).
hungarian.RemoveDataPrompt=Törölni szeretné a Decodium beállításait és személyes adatait: a QSO-napló adatbázisát, a gyorsítótárakat és a naplókat?%n%nVálassza a NEM lehetőséget a beállítások és a QSO-napló megtartásához (ajánlott, ha újratelepíti a Decodiumot).
japanese.RemoveDataPrompt=Decodium の設定と個人データ（QSO ログのデータベース・キャッシュ・ログ）を削除しますか？%n%n設定と QSO ログを残す場合は「いいえ」を選んでください（Decodium を再インストールする予定がある場合におすすめします）。
russian.RemoveDataPrompt=Удалить настройки Decodium и личные данные: базу данных журнала QSO, кэш и логи?%n%nВыберите НЕТ, чтобы сохранить настройки и журнал QSO (рекомендуется, если вы планируете переустановить Decodium).
chinesesimplified.RemoveDataPrompt=是否删除 Decodium 设置和个人数据：QSO 日志数据库、缓存和日志？%n%n选择“否”可保留设置和 QSO 日志（如果打算重新安装 Decodium，建议保留）。
chinesetraditional.RemoveDataPrompt=是否刪除 Decodium 設定和個人資料：QSO 日誌資料庫、快取與日誌？%n%n選擇「否」可保留設定和 QSO 日誌（若打算重新安裝 Decodium，建議保留）。
latvian.RemoveDataPrompt=Vai dzēst Decodium iestatījumus un personiskos datus: QSO žurnāla datubāzi, kešatmiņu un žurnālus?%n%nIzvēlieties NĒ, lai saglabātu iestatījumus un QSO žurnālu (ieteicams, ja plānojat Decodium instalēt no jauna).
dutch.RemoveDataPrompt=Wilt u de instellingen van Decodium en uw persoonlijke gegevens verwijderen: de QSO-logdatabase, caches en logbestanden?%n%nKies NEE om uw instellingen en QSO-log te behouden (aanbevolen als u Decodium opnieuw wilt installeren).

; 1.0.504 — descrizioni dei tipi di installazione e dei componenti. Erano
; ITALIANO FISSO nelle sezioni [Types]/[Components]: un utente inglese si
; trovava la pagina di scelta dei componenti in italiano anche con l'installer
; in inglese. Ora passano da qui, tradotte in tutte le lingue dell'installer.
english.TypeFull=Full (all 14 languages and sounds)
italian.TypeFull=Completa (tutte le 14 lingue e i suoni)
catalan.TypeFull=Completa (les 14 llengües i els sons)
danish.TypeFull=Fuld (alle 14 sprog og lyde)
german.TypeFull=Vollständig (alle 14 Sprachen und Klänge)
spanish.TypeFull=Completa (los 14 idiomas y los sonidos)
french.TypeFull=Complète (les 14 langues et les sons)
hungarian.TypeFull=Teljes (mind a 14 nyelv és a hangok)
japanese.TypeFull=完全 (14 言語すべてとサウンド)
russian.TypeFull=Полная (все 14 языков и звуки)
chinesesimplified.TypeFull=完整 (全部 14 种语言和提示音)
chinesetraditional.TypeFull=完整 (全部 14 種語言與提示音)
latvian.TypeFull=Pilna (visas 14 valodas un skaņas)
dutch.TypeFull=Volledig (alle 14 talen en geluiden)
english.TypeLite=Light, for slow PCs (English/Italian only, no sounds)
italian.TypeLite=Leggera per PC lenti (solo inglese/italiano, senza suoni)
catalan.TypeLite=Lleugera per a PC lents (només anglès/italià, sense sons)
danish.TypeLite=Let, til langsomme pc'er (kun engelsk/italiensk, uden lyde)
german.TypeLite=Schlank, für langsame PCs (nur Englisch/Italienisch, ohne Klänge)
spanish.TypeLite=Ligera para PC lentos (solo inglés/italiano, sin sonidos)
french.TypeLite=Légère pour PC lents (anglais/italien seulement, sans sons)
hungarian.TypeLite=Könnyű, lassú gépekre (csak angol/olasz, hangok nélkül)
japanese.TypeLite=軽量 (低速 PC 向け。英語/イタリア語のみ、サウンドなし)
russian.TypeLite=Облегчённая для медленных ПК (только английский/итальянский, без звуков)
chinesesimplified.TypeLite=精简 (适合慢速电脑：仅英语/意大利语，无提示音)
chinesetraditional.TypeLite=精簡 (適合慢速電腦：僅英語/義大利語，無提示音)
latvian.TypeLite=Viegla, lēniem datoriem (tikai angļu/itāļu, bez skaņām)
dutch.TypeLite=Licht, voor trage pc's (alleen Engels/Italiaans, zonder geluiden)
english.TypeCustom=Custom
italian.TypeCustom=Personalizzata
catalan.TypeCustom=Personalitzada
danish.TypeCustom=Brugerdefineret
german.TypeCustom=Benutzerdefiniert
spanish.TypeCustom=Personalizada
french.TypeCustom=Personnalisée
hungarian.TypeCustom=Egyéni
japanese.TypeCustom=カスタム
russian.TypeCustom=Выборочная
chinesesimplified.TypeCustom=自定义
chinesetraditional.TypeCustom=自訂
latvian.TypeCustom=Pielāgota
dutch.TypeCustom=Aangepast
english.CompSounds=Alert sounds (CQ, call, band, etc. ~3.5 MB)
italian.CompSounds=Suoni di avviso (CQ, chiamata, banda, ecc. ~3,5 MB)
catalan.CompSounds=Sons d'avís (CQ, crida, banda, etc. ~3,5 MB)
danish.CompSounds=Alarmlyde (CQ, kald, bånd osv. ~3,5 MB)
german.CompSounds=Hinweistöne (CQ, Anruf, Band usw. ~3,5 MB)
spanish.CompSounds=Sonidos de aviso (CQ, llamada, banda, etc. ~3,5 MB)
french.CompSounds=Sons d'alerte (CQ, appel, bande, etc. ~3,5 Mo)
hungarian.CompSounds=Figyelmeztető hangok (CQ, hívás, sáv stb. ~3,5 MB)
japanese.CompSounds=通知音 (CQ・呼び出し・バンドなど 約 3.5 MB)
russian.CompSounds=Звуки оповещений (CQ, вызов, диапазон и т. д. ~3,5 МБ)
chinesesimplified.CompSounds=提示音 (CQ、呼叫、波段等，约 3.5 MB)
chinesetraditional.CompSounds=提示音 (CQ、呼叫、波段等，約 3.5 MB)
latvian.CompSounds=Brīdinājuma skaņas (CQ, izsaukums, josla u. c. ~3,5 MB)
dutch.CompSounds=Waarschuwingsgeluiden (CQ, oproep, band enz. ~3,5 MB)
english.CompLangs=Additional languages beyond English/Italian (~10 MB)
italian.CompLangs=Lingue aggiuntive oltre inglese/italiano (~10 MB)
catalan.CompLangs=Llengües addicionals a més d'anglès/italià (~10 MB)
danish.CompLangs=Yderligere sprog ud over engelsk/italiensk (~10 MB)
german.CompLangs=Zusätzliche Sprachen über Englisch/Italienisch hinaus (~10 MB)
spanish.CompLangs=Idiomas adicionales además de inglés/italiano (~10 MB)
french.CompLangs=Langues supplémentaires en plus de l'anglais/italien (~10 Mo)
hungarian.CompLangs=További nyelvek az angolon/olaszon felül (~10 MB)
japanese.CompLangs=英語/イタリア語以外の追加言語 (約 10 MB)
russian.CompLangs=Дополнительные языки помимо английского/итальянского (~10 МБ)
chinesesimplified.CompLangs=英语/意大利语之外的其他语言 (约 10 MB)
chinesetraditional.CompLangs=英語/義大利語之外的其他語言 (約 10 MB)
latvian.CompLangs=Papildu valodas papildus angļu/itāļu (~10 MB)
dutch.CompLangs=Extra talen naast Engels/Italiaans (~10 MB)
[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

; 1.0.497 Fase 3 alleggerimento — installer modulare. NB: Live Map, Full
; Spectrum, FT2-Link e i modi extra sono COMPILATI nell'exe → non rimovibili
; come file (per quelli vale la Modalità PC lento a runtime). I componenti qui
; rimuovono solo ASSET: suoni e pacchetti-lingua aggiuntivi. Inglese e italiano
; (lingue base del fork) restano sempre installati.


[Types]
Name: "full";   Description: "{cm:TypeFull}"
Name: "lite";   Description: "{cm:TypeLite}"
Name: "custom"; Description: "{cm:TypeCustom}"; Flags: iscustom

[Components]
Name: "sounds"; Description: "{cm:CompSounds}"; Types: full custom
Name: "langs";  Description: "{cm:CompLangs}"; Types: full custom

[InstallDelete]
; 1.0.428 — PULIZIA OBBLIGATORIA della cartella di installazione: rimuove tutto il
; contenuto della versione precedente PRIMA di copiare i nuovi file (in aggiunta
; alla disinstallazione automatica in [Code]). Elimina anche eventuali cartelle
; vuote/residui (es. vecchie wsjtx_*_autogen) da installazioni precedenti.
Type: filesandordirs; Name: "{app}\*"
; Pulisci cache QML compilata da versioni precedenti — Qt6 la rigenera
; automaticamente dal .qml sorgente aggiornato. Senza questo, il vecchio
; .qmlc può essere caricato al posto del .qml nuovo, causando bug fantasma.
Type: filesandordirs; Name: "{app}\qml\decodium\*.qmlc"
Type: filesandordirs; Name: "{app}\qml\decodium\components\*.qmlc"
Type: filesandordirs; Name: "{app}\qml\decodium\qmlcache"
Type: filesandordirs; Name: "{app}\qmlcache"
; Pulisci anche le vecchie cache Qt/QML utente condivise da installazioni
; precedenti. Decodium usa una cache isolata per versione+path.
Type: filesandordirs; Name: "{localappdata}\IU8LMC\Decodium\cache\qmlcache"
Type: filesandordirs; Name: "{localappdata}\IU8LMC\Decodium\qmlcache"
Type: filesandordirs; Name: "{localappdata}\Decodium\cache\qmlcache"
Type: filesandordirs; Name: "{localappdata}\decodium4\cache\qmlcache"

[UninstallDelete]
; Rimuovi anche eventuali file generati dopo l'installazione dentro la
; directory dell'app. Con installazione per-utente, {app} corrisponde a:
; C:\Users\<utente>\AppData\Local\Programs\Decodium.
Type: filesandordirs; Name: "{app}\*"
Type: dirifempty; Name: "{app}"

[Files]
Source: "{#SourceRoot}\Avvia-Prime-Advanced.cmd"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceRoot}\Avvia-Prime-V11.cmd"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceRoot}\Profilo-Advanced.cmd"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceRoot}\LEGGIMI-Advanced.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceRoot}\PrimeMonitor.txt"; DestDir: "{app}"; Flags: ignoreversion
; Copia l'intero bundle portabile già preparato da windeployqt.
; In questo modo installer e portable restano sempre allineati 1:1.
; Esclude pollution di build CMake (oggetti, autogen, static libs, test, tools sperimentali).
; 1.0.428 — Esclusioni rinforzate: "wsjtx*" rimuove OGNI artefatto wsjtx residuo
; (l'exe build wsjtx_app_version.exe, wsjtx_config.h, libwsjtx_udp.a e le cartelle
; vuote wsjtx_*_autogen). Aggiunte anche Testing/, NVIDIA Corporation/, .claude/ e
; build_mingw64/ e build_ucrt64/ annidate = spazzatura di build. Niente DLL wsjtx → sicuro.
; Rimosso 'createallsubdirs': senza, Inno NON crea le cartelle che restano vuote
; dopo l'esclusione dei contenuti (es. *_autogen) — risolve le "cartelle vuote".
; 1.0.497 — TAGLIO PESO MORTO (~53MB): 6 codec immagine/video trascinati dal
; deploy MSYS2 ma ORFANI (verificato con tabella import: nessun file
; dell'install li carica; imageformats plugin = solo gif/ico/jpeg/svg; 0
; riferimenti nell'exe). Stesso caso di ffmpeg (--no-ffmpeg). Nessun cambio
; funzionale: Decodium usa PNG/JPEG/GIF/ICO/SVG, non HEVC/AV1/VP9/JPEG-XL/rsvg.
; 1.0.497 Fase 3 — bundle base (SEMPRE installato): esclude anche suoni e
; lingue-extra, che vengono ri-aggiunti sotto come componenti opzionali. Le
; lingue base inglese/italiano (decodium_en/it.qm) NON sono escluse qui → sempre
; presenti; solo i .qm delle altre 12 lingue e i qt_*.qm non-base sono opzionali.
; 1.0.734 - BUNDLE LEGGERO. Le DLL in fondo all'elenco Excludes non sono raggiunte da nessun
; eseguibile, plugin o modulo QML (grafo degli import letto da
; scripts/ci/check-bundle-dlls.py --orphans): codec video/immagine (x265, aom, vpx, jxl,
; rsvg, ...), stack glib/pango/cairo, gnutls e amici di librtmp, shaderc e
; le librerie non utilizzate. OpenSSL resta incluso per SSTV e TLS. Poi i driver SQL senza il loro client (Firebird, MySQL, PostgreSQL:
; l'app usa solo SQLite), i simulatori di sviluppo (sfrx, sfoxsim, ft8sim) e
; libhamlib-4_old.dll, che l'app ricrea da sola.
; La CI controlla anche il contenuto effettivamente installato e avvia decodium.exe.
; Dopo aver toccato quell'elenco: python scripts/ci/check-bundle-dlls.py <BuildDir>
; --exclude <nomi> deve rispondere "All imports resolve".
Source: "{#BuildDir}\*"; DestDir: "{app}"; \
  Excludes: "cty.dat,wsjtx*,CMakeFiles\*,deploy\*,deploy_staging\*,map65\*,qmap\*,Testing\*,NVIDIA Corporation\*,.claude\*,build_mingw64\*,build_ucrt64\*,CMakeCache.txt,cmake_install.cmake,CTestTestfile.cmake,Makefile,build.ninja,.ninja_*,compile_commands.json,*.obj,*.d,*.a,*.rc,*_autogen\*,.qt\*,tests\*,tools\*,bundle_fixup\*,qrc_*.cpp,qrc_*.cpp.depends,*.qrc.depends,*.cmake,VersionInfo_*.h,VersionResource_*.rc,DartConfiguration.tcl,CPack*.cmake,sounds\*,decodium_ca.qm,decodium_da.qm,decodium_de.qm,decodium_es.qm,decodium_fr.qm,decodium_hu.qm,decodium_ja.qm,decodium_lv.qm,decodium_nl.qm,decodium_ro.qm,decodium_ru.qm,decodium_zh.qm,decodium_zh_TW.qm,translations\qt_*.qm,libaom.dll,libbluray-3.dll,libboost_atomic-mt.dll,libboost_chrono-mt.dll,libboost_date_time-mt.dll,libbrotlienc.dll,libcairo-2.dll,libcairo-gobject-2.dll,libdatrie-1.dll,libexpat-1.dll,libfftw3f_threads-3.dll,libfontconfig-1.dll,libfribidi-0.dll,libgdk_pixbuf-2.0-0.dll,libgme.dll,libgmp-10.dll,libgnutls-30.dll,libgsm.dll,libhamlib-4_old.dll,libhogweed-6.dll,libhwy.dll,libidn2-0.dll,libjxl.dll,libjxl_cms.dll,libjxl_threads.dll,liblc3-1.dll,liblcms2-2.dll,libmodplug-1.dll,libmp3lame-0.dll,libnettle-8.dll,libogg-0.dll,libopencore-amrnb-0.dll,libopencore-amrwb-0.dll,libopus-0.dll,libp11-kit-0.dll,libpango-1.0-0.dll,libpangocairo-1.0-0.dll,libpangoft2-1.0-0.dll,libpangowin32-1.0-0.dll,libpixman-1-0.dll,librsvg-2-2.dll,librtmp-1.dll,libshaderc_shared.dll,libsoxr.dll,libspeex-1.dll,libsrt.dll,libssh.dll,libtasn1-6.dll,libthai-0.dll,libtheoradec-2.dll,libtheoraenc-2.dll,libunistring-5.dll,libva.dll,libva_win32.dll,libvorbis-0.dll,libvorbisenc-2.dll,libvpl-2.dll,libvpx-1.dll,libx264-165.dll,libx265-215.dll,libxml2-16.dll,libzvbi-0.dll,xvidcore.dll,qsqlibase.dll,qsqlmysql.dll,qsqlpsql.dll,sfrx.exe,sfoxsim.exe,ft8sim.exe"; \
  Flags: ignoreversion recursesubdirs

; Asset DXCC obbligatorio. Senza skipifsourcedoesntexist, Inno Setup interrompe
; la build anziché produrre un installer che fallirà al primo avvio.
Source: "{#BuildDir}\cty.dat"; DestDir: "{app}"; Flags: ignoreversion

; Lingue base (sempre): i qt_*.qm inglese/italiano ri-aggiunti (gli altri sono nel componente 'langs')
Source: "{#BuildDir}\translations\qt_en.qm"; DestDir: "{app}\translations"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\translations\qt_it.qm"; DestDir: "{app}\translations"; Flags: ignoreversion skipifsourcedoesntexist

; COMPONENTE 'sounds' — suoni di avviso (~3,5 MB)
Source: "{#BuildDir}\sounds\*"; DestDir: "{app}\sounds"; Components: sounds; Flags: ignoreversion recursesubdirs skipifsourcedoesntexist

; COMPONENTE 'langs' — lingue aggiuntive: .qm Decodium delle altre 12 lingue + qt_*.qm non-base
Source: "{#BuildDir}\decodium_ca.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_da.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_de.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_es.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_fr.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_hu.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_ja.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_lv.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_nl.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_ro.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_ru.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_zh.qm";    DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\decodium_zh_TW.qm"; DestDir: "{app}"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\translations\qt_*.qm"; DestDir: "{app}\translations"; Excludes: "qt_en.qm,qt_it.qm"; Components: langs; Flags: ignoreversion skipifsourcedoesntexist

; File licenza fuori dal bundle
Source: "{#SourceRoot}\packaging\windows\Run-PrimeSync-V19.cmd"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceRoot}\COPYING"; DestDir: "{app}"; DestName: "COPYING.txt"; Flags: ignoreversion skipifsourcedoesntexist

; DecoPort — com0com 3.0.0.0, il "Null-modem emulator" di Vyacheslav Frolov
; (GPL 2 o successiva, https://com0com.sourceforge.net/), invariato, con i suoi
; sorgenti e la sua licenza come chiede la GPL. Non si installa qui: lo installa
; DecoPort quando l'utente chiede le porte COM virtuali, dopo averne controllato
; l'impronta. Provenienza e impronte: third_party\com0com\NOTICE.md.
Source: "{#SourceRoot}\third_party\com0com\*"; DestDir: "{app}\com0com"; Flags: ignoreversion

[Icons]
Name: "{group}\Decodium Prime Advanced"; Filename: "{app}\Avvia-Prime-Advanced.cmd"; WorkingDir: "{app}"; IconFilename: "{app}\{#AppExeName}"
Name: "{group}\{#AppName}";              Filename: "{app}\{#AppExeName}"; IconFilename: "{app}\{#AppExeName}"
Name: "{group}\Decodium PrimeSync V19"; Filename: "{app}\Run-PrimeSync-V19.cmd"; WorkingDir: "{app}"; IconFilename: "{app}\{#AppExeName}"; Comment: "FT8 PrimeSync V19"
Name: "{group}\Disinstalla {#AppName}";  Filename: "{uninstallexe}"
; Decodium RX: ricevitore FT8/FT4/FT2 da terminale (solo RX), come su DecodiumOS.
Name: "{group}\Decodium RX (terminale)"; Filename: "{app}\decodium-rx.exe"; WorkingDir: "{app}"; IconFilename: "{app}\{#AppExeName}"; Comment: "Ricezione FT8, FT4 e FT2 da terminale, solo RX"
Name: "{autodesktop}\{#AppName}";        Filename: "{app}\{#AppExeName}"; IconFilename: "{app}\{#AppExeName}"; Tasks: desktopicon

; 1.0.482 — [Registry] rimossa di proposito: Decodium non scrive PIU' nulla di suo
; nel registro (richiesta utente). Le vecchie voci InstallPath/Version sotto
; HKCU\Software\IU8LMC\Decodium non erano lette da nessuna parte del codice, e
; ricrearle avrebbe vanificato la bonifica fatta da DecodiumStorageMigration.
; L'unica chiave che resta e' quella di Windows in ...\CurrentVersion\Uninstall,
; gestita da Inno stesso: e' il meccanismo di "App e funzionalita'", non roba nostra.

[Run]
; 1.0.430 — avvio automatico DISABILITATO: a fine installazione interattiva viene
; PROPOSTO (non forzato) il riavvio del PC con avviso consigliato (vedi [Code],
; CurStepChanged). Lanciare l'app qui e poi proporre il reboot sarebbe confuso:
; l'utente riapre Decodium dall'icona desktop / menu Start quando preferisce. Per
; tornare al comportamento classico (avvio app subito) riabilita la riga sottostante.
; Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(AppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[Code]
var
  DecoPortPage: TInputQueryWizardPage;
  DecolinkPage: TInputOptionWizardPage;
  DecolinkDownload: TDownloadWizardPage;
  DecolinkSetupFile: String;

const
  { Decolink: versione fissata, con il suo SHA-256 pubblicato nella release. Si
    aggiorna a mano a ogni nuova release di Decolink: un indirizzo "ultima
    versione" non si puo' controllare contro un checksum. }
  DecolinkUrl =
    'https://github.com/iu8lmc/Decolink/releases/download/v2.5.3/Decolink-2.5.3-installa.exe';
  DecolinkFileName = 'Decolink-2.5.3-installa.exe';
  DecolinkSha256 = 'f683c450bb58cc61d9c2b6c292bda7ad9ac26f05e60959d3dc1607c9a0a5b16c';

const
  AppUninstallKey =
    'Software\Microsoft\Windows\CurrentVersion\Uninstall\{D3C0D1A4-4000-4A10-8C64-6F7C3A6F4000}_is1';

{ Legge la UninstallString della versione gia' installata (prima HKCU = install
  per-utente, poi HKLM = eventuale install per-macchina). '' se non installata. }
function GetUninstallString: String;
var
  S: String;
begin
  S := '';
  if not RegQueryStringValue(HKCU, AppUninstallKey, 'UninstallString', S) then
    RegQueryStringValue(HKLM, AppUninstallKey, 'UninstallString', S);
  Result := S;
end;
{ 1.0.428 — Disinstallazione OBBLIGATORIA in automatico della versione precedente
  PRIMA di copiare i nuovi file (scelta utente). Gira in silenzio e senza riavvio
  (il reboot viene proposto a fine installazione). L'uninstaller di Inno si auto-copia
  in temp e ritorna subito: dopo Exec attendiamo che la chiave di disinstallazione
  sparisca (max ~30s) cosi' la copia dei nuovi file non va in conflitto con la
  cancellazione dei vecchi. La pulizia della cartella e' rinforzata anche dalla
  sezione InstallDelete sulla cartella app. }
procedure UninstallPreviousVersion;
var
  UninstStr: String;
  ResultCode, Waited: Integer;
begin
  UninstStr := GetUninstallString;
  if UninstStr = '' then
    Exit;
  UninstStr := RemoveQuotes(UninstStr);
  Exec(UninstStr, '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE,
       ewWaitUntilTerminated, ResultCode);
  Waited := 0;
  while (GetUninstallString <> '') and (Waited < 60) do
  begin
    Sleep(500);
    Waited := Waited + 1;
  end;
end;

{ Pulizia della disinstallazione: impostazioni, log QSO e dati locali vengono
  conservati per impostazione predefinita. L'utente puo' chiedere esplicitamente
  di rimuoverli alla fine della disinstallazione.

  ATTENZIONE, TRAPPOLA: questa procedura gira ANCHE durante l'auto-disinstallazione
  che UninstallPreviousVersion esegue a OGNI aggiornamento (con /VERYSILENT). Senza
  la guardia UninstallSilent ogni update azzererebbe impostazioni e log QSO di tutti
  gli utenti. Percio': silenzioso = aggiornamento = non si tocca NULLA.

  Impostazioni (.ini), registro legacy e DATI personali restano intatti se
  l'utente non conferma la rimozione. Default del MsgBox = NO. }
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  ResultCode: Integer;
begin
  { 1.0.491 — cintura+bretelle a CloseApplications: PRIMA di rimuovere i file
    chiudi a forza Decodium e i suoi processi figli (anche se freezato), cosi'
    nessun file resta bloccato e l'uninstall non fallisce. Vale ANCHE
    nell'auto-uninstall silenzioso degli update (per questo NON e' sotto la
    guardia UninstallSilent). }
  if CurUninstallStep = usUninstall then
  begin
    Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM {#AppExeName} /T',
         '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
    Exit;
  end;

  if CurUninstallStep <> usPostUninstall then
    Exit;
  if UninstallSilent then
    Exit;

  { Settings, legacy registry values and personal data are removed together
    only after explicit confirmation. }
  if MsgBox(ExpandConstant('{cm:RemoveDataPrompt}'), mbConfirmation,
            MB_YESNO or MB_DEFBUTTON2) = IDYES then
  begin
    DelTree(ExpandConstant('{userappdata}\Decodium'), True, True, True);
    DelTree(ExpandConstant('{localappdata}\Decodium'), True, True, True);
    { layout legacy, se la migrazione non era mai girata }
    DelTree(ExpandConstant('{userappdata}\IU8LMC'), True, True, True);
    DelTree(ExpandConstant('{localappdata}\IU8LMC'), True, True, True);
    { log sparsi nella radice di %LOCALAPPDATA% (path del log corretto in 1.0.482) }
    DelTree(ExpandConstant('{localappdata}\decodium_*.log'), False, True, False);
    DelTree(ExpandConstant('{localappdata}\decodium_diagnostic*.bak'), False, True, False);
    { Registro legacy (pre-1.0.482 le impostazioni stavano qui). }
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Decodium');
    RegDeleteKeyIncludingSubkeys(HKCU, 'Software\IU8LMC');
  end;
end;

{ 1.0.571 - DecoPort mette la radio in rete, quindi la password si chiede QUI.
  Non viene salvata come l'hai scritta: al primo avvio Decodium ne ricava una
  chiave (PBKDF2-SHA256) e cancella la parola dal file. Lasciarla vuota e'
  legittimo e vuol dire "non pubblicare la radio": senza chiave il gateway si
  rifiuta di partire.
  1.0.583 - i campi sono DUE, password e conferma: quello che si scrive qui non
  si rilegge piu' da nessuna parte (diventa una chiave), quindi un refuso non
  scoperto significa un gateway che non parte o un altro PC che non entra. }
procedure InitializeWizard;
begin
  DecoPortPage := CreateInputQueryPage(wpSelectTasks,
    ExpandConstant('{cm:DecoPortPageTitle}'),
    ExpandConstant('{cm:DecoPortPageSubtitle}'),
    ExpandConstant('{cm:DecoPortPageText}'));
  DecoPortPage.Add(ExpandConstant('{cm:DecoPortPasswordLabel}'), True);
  DecoPortPage.Add(ExpandConstant('{cm:DecoPortPasswordConfirmLabel}'), True);

  { 1.0.663 - Decolink e' facoltativo: la risposta predefinita e' "non adesso", e
    in installazione silenziosa le pagine non compaiono, quindi non si scarica
    niente. }
  DecolinkPage := CreateInputOptionPage(DecoPortPage.ID,
    ExpandConstant('{cm:DecolinkPageTitle}'),
    ExpandConstant('{cm:DecolinkPageSubtitle}'),
    ExpandConstant('{cm:DecolinkPageText}'),
    True, False);
  DecolinkPage.Add(ExpandConstant('{cm:DecolinkYes}'));
  DecolinkPage.Add(ExpandConstant('{cm:DecolinkNo}'));
  DecolinkPage.SelectedValueIndex := 1;
  DecolinkDownload := CreateDownloadPage(SetupMessage(msgWizardPreparing),
    SetupMessage(msgPreparingDesc), nil);
  DecolinkSetupFile := '';
end;

{ Scarica Decolink se l'utente l'ha chiesto. Un fallimento NON blocca
  l'installazione di Decodium: si avvisa e si va avanti. }
procedure DownloadDecolink;
begin
  DecolinkSetupFile := '';
  DecolinkDownload.Clear;
  DecolinkDownload.Add(DecolinkUrl, DecolinkFileName, DecolinkSha256);
  DecolinkDownload.Show;
  try
    try
      DecolinkDownload.Download;
      DecolinkSetupFile := AddBackslash(ExpandConstant('{tmp}')) + DecolinkFileName;
    except
      DecolinkSetupFile := '';
      if not DecolinkDownload.AbortedByUser then
        MsgBox(FmtMessage(ExpandConstant('{cm:DecolinkDownloadFailed}'), [GetExceptionMessage]),
               mbInformation, MB_OK);
    end;
  finally
    DecolinkDownload.Hide;
  end;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if (DecoPortPage <> nil) and (CurPageID = DecoPortPage.ID) then
  begin
    { Una password di tre lettere non e' una password. Vuota si accetta: e' la
      scelta esplicita di non esporre la radio. }
    if (Length(DecoPortPage.Values[0]) > 0) and (Length(DecoPortPage.Values[0]) < 8) then
    begin
      MsgBox(ExpandConstant('{cm:DecoPortPasswordShort}'), mbError, MB_OK);
      Result := False;
    end
    else if DecoPortPage.Values[0] <> DecoPortPage.Values[1] then
    begin
      { Anche il caso "prima vuota, conferma piena" finisce qui: e' comunque un
        errore dell'utente, non una rinuncia a pubblicare la radio. }
      MsgBox(ExpandConstant('{cm:DecoPortPasswordMismatch}'), mbError, MB_OK);
      Result := False;
    end;
  end;

  if (DecolinkPage <> nil) and (CurPageID = DecolinkPage.ID)
     and (DecolinkPage.SelectedValueIndex = 0) then
    DownloadDecolink;
end;

{ Scrive la password nella radice di Decodium3.ini. Decodium al primo avvio la
  converte in chiave e la rimuove. }
procedure StoreDecoPortPassword;
var
  IniPath: String;
begin
  if (DecoPortPage = nil) or (Length(DecoPortPage.Values[0]) = 0) then
    exit;
  IniPath := ExpandConstant('{userappdata}\Decodium\Decodium3.ini');
  ForceDirectories(ExtractFileDir(IniPath));
  SetIniString('General', 'DecoPortPasswordPending', DecoPortPage.Values[0], IniPath);
  SetIniString('General', 'DecoPortAutoStart', 'true', IniPath);
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  ResultCode: Integer;
begin
  { Prima di copiare i file: disinstalla automaticamente la versione precedente. }
  if CurStep = ssInstall then
    UninstallPreviousVersion;

  if CurStep = ssPostInstall then
    StoreDecoPortPassword;

  { 1.0.430 — Riavvio PC OPZIONALE a fine installazione interattiva (era forzato
    nella 1.0.428). Mostriamo un avviso che RACCOMANDA VIVAMENTE il riavvio (audio,
    CAT e cache puliti); il pulsante predefinito e' "Si". Se l'utente accetta,
    riavvio con conto alla rovescia 15s; se rifiuta, nessun riavvio (riapre Decodium
    dall'icona quando vuole). Saltato in /SILENT e /VERYSILENT per non sorprendere
    flussi automatici/CI. shutdown /r funziona anche per utente non-admin
    (sessione interattiva = SeShutdownPrivilege). I testi (RebootPrompt/RebootCountdown)
    sono localizzati in tutte le 13 lingue via [CustomMessages] e seguono la lingua
    scelta nell'installer. }
  if (CurStep = ssDone) and (not WizardSilent) and (DecolinkSetupFile <> '') then
  begin
    { L'installer di Decolink ha le sue due scelte: lo si lascia parlare. Si
      aspetta che finisca, cosi' la proposta di riavvio viene dopo. }
    if (not FileExists(DecolinkSetupFile))
       or (not Exec(DecolinkSetupFile, '', '', SW_SHOWNORMAL,
                    ewWaitUntilTerminated, ResultCode)) then
      MsgBox(ExpandConstant('{cm:DecolinkInstallFailed}'), mbInformation, MB_OK);
  end;

  if (CurStep = ssDone) and (not WizardSilent) then
  begin
    if MsgBox(ExpandConstant('{cm:RebootPrompt}'),
              mbConfirmation, MB_YESNO or MB_DEFBUTTON1) = IDYES then
      Exec(ExpandConstant('{sys}\shutdown.exe'),
           '/r /t 15 /c "' + ExpandConstant('{cm:RebootCountdown}') + '"',
           '', SW_HIDE, ewNoWait, ResultCode);
  end;
end;

