#!/usr/bin/env python3
"""Generate the localized OceanTerm user manual.

Outputs docs/manual/<lang>.html plus per-language diagram images under
docs/manual/img/. The HTML is rendered in-app by wxHtmlWindow, so markup is
kept to the subset it supports (headings, lists, tables, images, inline
styles only where needed).

Regenerate after editing translations:
    python3 docs/gen_manual.py
"""

import os

ROOT = os.path.dirname(os.path.abspath(__file__))
OUT_DIR = os.path.join(ROOT, "manual")
IMG_DIR = os.path.join(OUT_DIR, "img")

LANGS = ["en", "zh_CN", "zh_TW", "fr", "de", "ru", "ja", "it", "fi"]

DRAG_HINT = {
    "en": "Drag a tab to reorder it", "zh_CN": "拖动标签页可调整顺序",
    "zh_TW": "拖曳分頁可調整順序",     "fr": "Faites glisser un onglet pour le réorganiser",
    "de": "Tab ziehen, um die Reihenfolge zu ändern", "ru": "Перетащите вкладку, чтобы изменить порядок",
    "ja": "タブをドラッグして並べ替え", "it": "Trascina una scheda per riordinarla",
    "fi": "Vedä välilehteä muuttaaksesi järjestystä",
}

# ---------------------------------------------------------------------------
# Manual content: per language a list of (section_title, section_body_html)
# {lang} inside bodies is replaced with the language code for image names.
# ---------------------------------------------------------------------------

T = {}

T["en"] = [
    ("Main window",
     '<img src="img/main_window.png"><br>'
     '<ul>'
     '<li><b>Menu button</b> (top-left): opens Settings, the device list and this Help.</li>'
     '<li><b>Tabs</b>: each tab is one terminal session. The blue tab is the active one.</li>'
     '<li><b>+</b> button: opens a new local terminal tab.</li>'
     '<li><b>Terminal area</b>: the active session\'s output and input.</li>'
     '</ul>'),
    ("Connecting to a device",
     '<ul>'
     '<li>Open the <b>device list</b> from the menu button and click a device to open an SSH session in a new tab.</li>'
     '<li>To add a device, fill in <b>name, username, host address, port</b> (default 22), <b>group</b> and an auth method — <b>password</b> or <b>private key</b> — then save.</li>'
     '<li>A <b>local terminal</b> tab runs a shell on this computer. It opens by default on launch and via the <b>+</b> button.</li>'
     '</ul>'),
    ("Tabs",
     '<ul>'
     '<li>Click a tab to switch to it; click its <b>×</b> to close it. Closing the last tab opens a new local terminal.</li>'
     '<li><b>Double-click</b> a tab label to rename it.</li>'
     '<li><b>Drag</b> a tab left or right to reorder it — the tab follows the cursor and a blue line marks the drop position.</li>'
     '<li>When tabs no longer fit, the <b>≡</b> menu lists the hidden ones; clicking one brings it to the front.</li>'
     '</ul>'
     '<img src="img/tabs_strip.png">'
     '<p><i>' + DRAG_HINT["en"] + '</i></p>'),
    ("Using the terminal",
     '<ul>'
     '<li>Text is rendered with the selected theme. Scroll back through history with the <b>mouse wheel</b>; typing or pressing a key returns to the bottom. <b>Ctrl+Home</b> / <b>Ctrl+End</b> jump to the top / bottom.</li>'
     '<li><b>Select</b> text by dragging — selection flows across whole lines. Use the copy shortcut to put it on the clipboard.</li>'
     '<li><b>Right-click</b> for a context menu: Copy, Paste, Horizontal Split, Vertical Split, Close Panel.</li>'
     '<li>Pasting is limited to 64 KB of text per paste.</li>'
     '</ul>'),
    ("Split panes",
     '<p>Right-click inside a terminal and choose <b>Horizontal Split</b> or <b>Vertical Split</b> to divide the pane. Each pane is an independent terminal with its own session input. Choose <b>Close Panel</b> to remove a pane and merge its space back.</p>'),
    ("File transfer (SSH sessions)",
     '<p>In an SSH session, type <code>download</code> or <code>upload</code> and press <b>Enter</b>. OceanTerm intercepts the command and opens the file transfer dialog instead of sending it to the remote shell.</p>'
     '<ul>'
     '<li>The dialog shows <b>local</b> and <b>remote</b> file lists side by side.</li>'
     '<li>Select files to transfer; progress and results are listed per task.</li>'
     '</ul>'),
    ("Settings",
     '<p>Open <b>Settings</b> from the menu button:</p>'
     '<ul>'
     '<li><b>Basic</b>: language (follow system or pick one of nine), monospace font family and font size.</li>'
     '<li><b>Theme</b>: terminal color theme with a live preview.</li>'
     '</ul>'
     '<p>Language changes take effect after restarting the app.</p>'),
    ("Keyboard shortcuts",
     '<table border="1" cellpadding="6" cellspacing="0">'
     '<tr><th>Action</th><th>macOS</th><th>Windows / Linux</th></tr>'
     '<tr><td>Zoom in / out</td><td>⌘ + = / -</td><td>Ctrl + = / -</td></tr>'
     '<tr><td>Reset zoom</td><td>⌘ + 0</td><td>Ctrl + 0</td></tr>'
     '<tr><td>Copy selection</td><td>⌘C</td><td>Ctrl+C (with selection)</td></tr>'
     '<tr><td>Paste</td><td>⌘V</td><td>Ctrl+V</td></tr>'
     '<tr><td>Interrupt remote command</td><td>⌃C</td><td>Ctrl+C (no selection)</td></tr>'
     '<tr><td>Scroll to top / bottom</td><td>Ctrl+Home / Ctrl+End</td><td>Ctrl+Home / Ctrl+End</td></tr>'
     '<tr><td>Context menu</td><td>Right-click</td><td>Right-click</td></tr>'
     '</table>'),
    ("App Store version notes",
     '<p>The Mac App Store build runs in the <b>sandbox</b>. The local terminal cannot read your shell startup files (<code>~/.zshrc</code>, <code>~/.bashrc</code>, …) and runs a limited shell instead — SSH connections are unaffected.</p>'),
    ("Tips",
     '<ul>'
     '<li>Group devices in the device list to keep large inventories tidy.</li>'
     '<li>Rename tabs (double-click) so long sessions are easy to spot.</li>'
     '<li>Use splits to watch logs in one pane while working in another.</li>'
     '</ul>'),
]

T["zh_CN"] = [
    ("主界面",
     '<img src="img/main_window.png"><br>'
     '<ul>'
     '<li><b>菜单按钮</b>（左上角）：打开设置、设备列表和本帮助。</li>'
     '<li><b>标签页</b>：每个标签页是一个终端会话，蓝色的是当前活动标签。</li>'
     '<li><b>+</b> 按钮：新建一个本地终端标签页。</li>'
     '<li><b>终端区域</b>：显示当前会话的输出并接受输入。</li>'
     '</ul>'),
    ("连接设备",
     '<ul>'
     '<li>从菜单按钮打开<b>设备列表</b>，点击设备即可在新标签页中建立 SSH 会话。</li>'
     '<li>添加设备需填写<b>名称、用户名、主机地址、端口</b>（默认 22）、<b>分组</b>，并选择认证方式——<b>密码</b>或<b>私钥</b>——然后保存。</li>'
     '<li><b>本地终端</b>标签页在本机运行 shell，启动时默认打开，也可通过 <b>+</b> 按钮新建。</li>'
     '</ul>'),
    ("标签页",
     '<ul>'
     '<li>点击标签页切换；点击 <b>×</b> 关闭。关闭最后一个标签页会自动新建本地终端。</li>'
     '<li><b>双击</b>标签名称可重命名。</li>'
     '<li><b>拖动</b>标签页可左右调整顺序——标签会跟随鼠标，蓝色竖线标示放置位置。</li>'
     '<li>标签过多放不下时，<b>≡</b> 菜单列出被隐藏的标签，点击即可切换。</li>'
     '</ul>'
     '<img src="img/tabs_strip.png">'
     '<p><i>' + DRAG_HINT["zh_CN"] + '</i></p>'),
    ("终端操作",
     '<ul>'
     '<li>文本按所选主题渲染。<b>滚轮</b>可向上翻看历史输出，输入或按键即回到底部；<b>Ctrl+Home</b> / <b>Ctrl+End</b> 直接跳到顶部 / 底部。</li>'
     '<li><b>拖动</b>鼠标选择文本——按行流式选择。用复制快捷键放入剪贴板。</li>'
     '<li><b>右键</b>弹出菜单：复制、粘贴、水平分屏、垂直分屏、关闭面板。</li>'
     '<li>单次粘贴文本上限为 64 KB。</li>'
     '</ul>'),
    ("分屏",
     '<p>在终端内<b>右键</b>选择<b>水平分屏</b>或<b>垂直分屏</b>即可拆分窗口。每个面板都是独立终端。选择<b>关闭面板</b>可移除该面板并还原空间。</p>'),
    ("文件传输（SSH 会话）",
     '<p>在 SSH 会话中输入 <code>download</code> 或 <code>upload</code> 并按 <b>Enter</b>。OceanTerm 会拦截该命令并打开文件传输对话框，而不是发给远端 shell。</p>'
     '<ul>'
     '<li>对话框并排显示<b>本地</b>和<b>远程</b>文件列表。</li>'
     '<li>选择要传输的文件；每个任务的进度和结果都会列出。</li>'
     '</ul>'),
    ("设置",
     '<p>从菜单按钮打开<b>设置</b>：</p>'
     '<ul>'
     '<li><b>基础</b>：语言（跟随系统或从 9 种语言中选择）、等宽字体和字号。</li>'
     '<li><b>主题</b>：终端配色主题，带实时预览。</li>'
     '</ul>'
     '<p>语言更改需要重启应用后生效。</p>'),
    ("键盘快捷键",
     '<table border="1" cellpadding="6" cellspacing="0">'
     '<tr><th>操作</th><th>macOS</th><th>Windows / Linux</th></tr>'
     '<tr><td>放大 / 缩小</td><td>⌘ + = / -</td><td>Ctrl + = / -</td></tr>'
     '<tr><td>重置缩放</td><td>⌘ + 0</td><td>Ctrl + 0</td></tr>'
     '<tr><td>复制选区</td><td>⌘C</td><td>Ctrl+C（有选区时）</td></tr>'
     '<tr><td>粘贴</td><td>⌘V</td><td>Ctrl+V</td></tr>'
     '<tr><td>中断远端命令</td><td>⌃C</td><td>Ctrl+C（无选区时）</td></tr>'
     '<tr><td>滚动到顶部 / 底部</td><td>Ctrl+Home / Ctrl+End</td><td>Ctrl+Home / Ctrl+End</td></tr>'
     '<tr><td>右键菜单</td><td>右键</td><td>右键</td></tr>'
     '</table>'),
    ("App Store 版本说明",
     '<p>Mac App Store 版本运行在<b>沙盒</b>中。本地终端无法读取你的 shell 启动文件（<code>~/.zshrc</code>、<code>~/.bashrc</code> 等），将运行受限的 shell——SSH 连接不受影响。</p>'),
    ("使用技巧",
     '<ul>'
     '<li>在设备列表中给设备分组，便于管理大量主机。</li>'
     '<li>双击重命名标签页，长会话更容易辨认。</li>'
     '<li>用分屏一边看日志一边操作，效率更高。</li>'
     '</ul>'),
]

T["zh_TW"] = [
    ("主介面",
     '<img src="img/main_window.png"><br>'
     '<ul>'
     '<li><b>選單按鈕</b>（左上角）：開啟設定、裝置列表與本說明。</li>'
     '<li><b>分頁</b>：每個分頁是一個終端機工作階段，藍色的是目前使用中的分頁。</li>'
     '<li><b>+</b> 按鈕：開啟新的本機終端機分頁。</li>'
     '<li><b>終端機區域</b>：顯示目前工作階段的輸出並接受輸入。</li>'
     '</ul>'),
    ("連線裝置",
     '<ul>'
     '<li>從選單按鈕開啟<b>裝置列表</b>，點擊裝置即可在新分頁建立 SSH 工作階段。</li>'
     '<li>新增裝置需填寫<b>名稱、使用者名稱、主機位址、連接埠</b>（預設 22）、<b>群組</b>，並選擇驗證方式——<b>密碼</b>或<b>私鑰</b>——然後儲存。</li>'
     '<li><b>本機終端機</b>分頁在本機執行 shell，啟動時預設開啟，也可透過 <b>+</b> 按鈕新增。</li>'
     '</ul>'),
    ("分頁",
     '<ul>'
     '<li>點擊分頁切換；點擊 <b>×</b> 關閉。關閉最後一個分頁會自動新增本機終端機。</li>'
     '<li><b>雙擊</b>分頁名稱可重新命名。</li>'
     '<li><b>拖曳</b>分頁可左右調整順序——分頁會跟隨滑鼠，藍色直線標示放置位置。</li>'
     '<li>分頁過多放不下時，<b>≡</b> 選單列出被隱藏的分頁，點擊即可切換。</li>'
     '</ul>'
     '<img src="img/tabs_strip.png">'
     '<p><i>' + DRAG_HINT["zh_TW"] + '</i></p>'),
    ("終端機操作",
     '<ul>'
     '<li>文字依所選主題呈現。<b>滾輪</b>可向上翻看歷史輸出，輸入或按鍵即回到底部；<b>Ctrl+Home</b> / <b>Ctrl+End</b> 直接跳到頂部 / 底部。</li>'
     '<li><b>拖曳</b>滑鼠選取文字——按行流式選取。用複製快捷鍵放入剪貼簿。</li>'
     '<li><b>按右鍵</b>彈出選單：複製、貼上、水平分割、垂直分割、關閉面板。</li>'
     '<li>單次貼上文字上限為 64 KB。</li>'
     '</ul>'),
    ("分割窗格",
     '<p>在終端機內<b>按右鍵</b>選擇<b>水平分割</b>或<b>垂直分割</b>即可拆分視窗。每個面板都是獨立終端機。選擇<b>關閉面板</b>可移除該面板並還原空間。</p>'),
    ("檔案傳輸（SSH 工作階段）",
     '<p>在 SSH 工作階段中輸入 <code>download</code> 或 <code>upload</code> 並按 <b>Enter</b>。OceanTerm 會攔截該指令並開啟檔案傳輸對話方塊，而不是傳給遠端 shell。</p>'
     '<ul>'
     '<li>對話方塊並排顯示<b>本機</b>與<b>遠端</b>檔案列表。</li>'
     '<li>選擇要傳輸的檔案；每個任務的進度與結果都會列出。</li>'
     '</ul>'),
    ("設定",
     '<p>從選單按鈕開啟<b>設定</b>：</p>'
     '<ul>'
     '<li><b>基礎</b>：語言（跟隨系統或從 9 種語言中選擇）、等寬字型與字級。</li>'
     '<li><b>主題</b>：終端機配色主題，附即時預覽。</li>'
     '</ul>'
     '<p>語言變更需要重新啟動應用程式後生效。</p>'),
    ("鍵盤快捷鍵",
     '<table border="1" cellpadding="6" cellspacing="0">'
     '<tr><th>操作</th><th>macOS</th><th>Windows / Linux</th></tr>'
     '<tr><td>放大 / 縮小</td><td>⌘ + = / -</td><td>Ctrl + = / -</td></tr>'
     '<tr><td>重設縮放</td><td>⌘ + 0</td><td>Ctrl + 0</td></tr>'
     '<tr><td>複製選取範圍</td><td>⌘C</td><td>Ctrl+C（有選取時）</td></tr>'
     '<tr><td>貼上</td><td>⌘V</td><td>Ctrl+V</td></tr>'
     '<tr><td>中斷遠端指令</td><td>⌃C</td><td>Ctrl+C（無選取時）</td></tr>'
     '<tr><td>捲動至頂部 / 底部</td><td>Ctrl+Home / Ctrl+End</td><td>Ctrl+Home / Ctrl+End</td></tr>'
     '<tr><td>右鍵選單</td><td>按右鍵</td><td>按右鍵</td></tr>'
     '</table>'),
    ("App Store 版本說明",
     '<p>Mac App Store 版本運行在<b>沙盒</b>中。本機終端機無法讀取你的 shell 啟動檔（<code>~/.zshrc</code>、<code>~/.bashrc</code> 等），將執行受限的 shell——SSH 連線不受影響。</p>'),
    ("使用技巧",
     '<ul>'
     '<li>在裝置列表中為裝置分組，便於管理大量主機。</li>'
     '<li>雙擊重新命名分頁，長時間工作階段更容易辨認。</li>'
     '<li>用分割視窗一邊看記錄檔一邊操作，效率更高。</li>'
     '</ul>'),
]

T["fr"] = [
    ("Fenêtre principale",
     '<img src="img/main_window.png"><br>'
     '<ul>'
     '<li><b>Bouton menu</b> (en haut à gauche) : ouvre les Réglages, la liste des appareils et cette aide.</li>'
     '<li><b>Onglets</b> : chaque onglet est une session de terminal. L\'onglet bleu est l\'actif.</li>'
     '<li>Bouton <b>+</b> : ouvre un nouvel onglet de terminal local.</li>'
     '<li><b>Zone terminal</b> : affichage et saisie de la session active.</li>'
     '</ul>'),
    ("Se connecter à un appareil",
     '<ul>'
     '<li>Ouvrez la <b>liste des appareils</b> depuis le bouton menu et cliquez un appareil pour ouvrir une session SSH dans un nouvel onglet.</li>'
     '<li>Pour ajouter un appareil, renseignez <b>nom, nom d\'utilisateur, adresse hôte, port</b> (22 par défaut), <b>groupe</b> et un mode d\'authentification — <b>mot de passe</b> ou <b>clé privée</b> — puis enregistrez.</li>'
     '<li>Un onglet <b>terminal local</b> exécute un shell sur cet ordinateur. Il s\'ouvre par défaut au lancement et via le bouton <b>+</b>.</li>'
     '</ul>'),
    ("Onglets",
     '<ul>'
     '<li>Cliquez un onglet pour basculer ; cliquez <b>×</b> pour le fermer. Fermer le dernier onglet ouvre un nouveau terminal local.</li>'
     '<li><b>Double-cliquez</b> le libellé d\'un onglet pour le renommer.</li>'
     '<li><b>Faites glisser</b> un onglet pour le réorganiser — il suit le curseur et une ligne bleue marque la position de dépôt.</li>'
     '<li>Quand les onglets ne tiennent plus, le menu <b>≡</b> liste ceux qui sont masqués ; cliquez-en un pour l\'activer.</li>'
     '</ul>'
     '<img src="img/tabs_strip.png">'
     '<p><i>' + DRAG_HINT["fr"] + '</i></p>'),
    ("Utiliser le terminal",
     '<ul>'
     '<li>Le texte est affiché avec le thème choisi. Faites défiler l\'historique à la <b>molette</b> ; taper ou appuyer sur une touche ramène en bas. <b>Ctrl+Origine</b> / <b>Ctrl+Fin</b> vont en haut / en bas.</li>'
     '<li><b>Sélectionnez</b> du texte en le faisant glisser — la sélection suit les lignes entières. Copiez avec le raccourci prévu.</li>'
     '<li><b>Clic droit</b> pour le menu contextuel : Copier, Coller, Division horizontale, Division verticale, Fermer le panneau.</li>'
     '<li>Le collage est limité à 64 Ko de texte.</li>'
     '</ul>'),
    ("Panneaux fractionnés",
     '<p>Faites un <b>clic droit</b> dans un terminal et choisissez <b>Division horizontale</b> ou <b>Division verticale</b> pour diviser le panneau. Chaque panneau est un terminal indépendant. Choisissez <b>Fermer le panneau</b> pour le supprimer et récupérer l\'espace.</p>'),
    ("Transfert de fichiers (sessions SSH)",
     '<p>Dans une session SSH, tapez <code>download</code> ou <code>upload</code> puis appuyez sur <b>Entrée</b>. OceanTerm intercepte la commande et ouvre la boîte de dialogue de transfert au lieu de l\'envoyer au shell distant.</p>'
     '<ul>'
     '<li>La boîte affiche côte à côte les fichiers <b>locaux</b> et <b>distant</b>.</li>'
     '<li>Sélectionnez les fichiers à transférer ; la progression et le résultat de chaque tâche sont listés.</li>'
     '</ul>'),
    ("Réglages",
     '<p>Ouvrez <b>Réglages</b> depuis le bouton menu :</p>'
     '<ul>'
     '<li><b>Base</b> : langue (suivre le système ou choisir parmi neuf), police monospace et taille de police.</li>'
     '<li><b>Thème</b> : thème de couleurs du terminal avec aperçu en direct.</li>'
     '</ul>'
     '<p>Le changement de langue prend effet après redémarrage de l\'application.</p>'),
    ("Raccourcis clavier",
     '<table border="1" cellpadding="6" cellspacing="0">'
     '<tr><th>Action</th><th>macOS</th><th>Windows / Linux</th></tr>'
     '<tr><td>Zoom avant / arrière</td><td>⌘ + = / -</td><td>Ctrl + = / -</td></tr>'
     '<tr><td>Réinitialiser le zoom</td><td>⌘ + 0</td><td>Ctrl + 0</td></tr>'
     '<tr><td>Copier la sélection</td><td>⌘C</td><td>Ctrl+C (avec sélection)</td></tr>'
     '<tr><td>Coller</td><td>⌘V</td><td>Ctrl+V</td></tr>'
     '<tr><td>Interrompre la commande distante</td><td>⌃C</td><td>Ctrl+C (sans sélection)</td></tr>'
     '<tr><td>Défiler en haut / en bas</td><td>Ctrl+Origine / Ctrl+Fin</td><td>Ctrl+Origine / Ctrl+Fin</td></tr>'
     '<tr><td>Menu contextuel</td><td>Clic droit</td><td>Clic droit</td></tr>'
     '</table>'),
    ("Remarques sur la version App Store",
     '<p>La version Mac App Store s\'exécute dans le <b>sandbox</b>. Le terminal local ne peut pas lire vos fichiers de démarrage du shell (<code>~/.zshrc</code>, <code>~/.bashrc</code>…) et utilise un shell limité — les connexions SSH ne sont pas affectées.</p>'),
    ("Conseils",
     '<ul>'
     '<li>Regroupez les appareils dans la liste pour gérer facilement un grand parc.</li>'
     '<li>Renommez les onglets (double-clic) pour repérer les sessions longues.</li>'
     '<li>Utilisez les divisions pour surveiller des journaux dans un panneau et travailler dans l\'autre.</li>'
     '</ul>'),
]

T["de"] = [
    ("Hauptfenster",
     '<img src="img/main_window.png"><br>'
     '<ul>'
     '<li><b>Menüschaltfläche</b> (oben links): öffnet Einstellungen, die Geräteliste und diese Hilfe.</li>'
     '<li><b>Tabs</b>: jeder Tab ist eine Terminalsitzung. Der blaue Tab ist der aktive.</li>'
     '<li><b>+</b>-Schaltfläche: öffnet einen neuen lokalen Terminal-Tab.</li>'
     '<li><b>Terminalbereich</b>: Ausgabe und Eingabe der aktiven Sitzung.</li>'
     '</ul>'),
    ("Verbindung zu einem Gerät",
     '<ul>'
     '<li>Öffnen Sie die <b>Geräteliste</b> über die Menüschaltfläche und klicken Sie ein Gerät an, um eine SSH-Sitzung in einem neuen Tab zu öffnen.</li>'
     '<li>Tragen Sie beim Hinzufügen eines Geräts <b>Name, Benutzername, Hostadresse, Port</b> (Standard 22), <b>Gruppe</b> und eine Authentifizierungsmethode — <b>Passwort</b> oder <b>privater Schlüssel</b> — ein und speichern Sie.</li>'
     '<li>Ein <b>lokaler Terminal</b>-Tab führt eine Shell auf diesem Computer aus. Er öffnet standardmäßig beim Start und über die <b>+</b>-Schaltfläche.</li>'
     '</ul>'),
    ("Tabs",
     '<ul>'
     '<li>Klicken Sie einen Tab zum Wechseln an; <b>×</b> schließt ihn. Das Schließen des letzten Tabs öffnet ein neues lokales Terminal.</li>'
     '<li><b>Doppelklicken</b> Sie ein Tab-Label zum Umbenennen.</li>'
     '<li><b>Ziehen</b> Sie einen Tab zum Neuordnen — er folgt dem Cursor und eine blaue Linie markiert die Ablageposition.</li>'
     '<li>Wenn Tabs nicht mehr passen, listet das <b>≡</b>-Menü die ausgeblendeten; ein Klick bringt sie nach vorn.</li>'
     '</ul>'
     '<img src="img/tabs_strip.png">'
     '<p><i>' + DRAG_HINT["de"] + '</i></p>'),
    ("Terminal bedienen",
     '<ul>'
     '<li>Text wird mit dem gewählten Theme dargestellt. Scrollen Sie mit dem <b>Mausrad</b> durch den Verlauf; Tippen oder eine Taste kehrt zum Ende zurück. <b>Strg+Pos1</b> / <b>Strg+Ende</b> springen nach oben / unten.</li>'
     '<li><b>Markieren</b> Sie Text per Ziehen — zeilenweise Fließauswahl. Kopieren Sie mit der Kopierfunktion.</li>'
     '<li><b>Rechtsklick</b> öffnet das Kontextmenü: Kopieren, Einfügen, Horizontale Teilung, Vertikale Teilung, Bereich schließen.</li>'
     '<li>Einfügen ist auf 64 KB Text pro Vorgang begrenzt.</li>'
     '</ul>'),
    ("Geteilte Bereiche",
     '<p>Klicken Sie mit der <b>rechten Maustaste</b> in ein Terminal und wählen Sie <b>Horizontale Teilung</b> oder <b>Vertikale Teilung</b>. Jeder Bereich ist ein eigenständiges Terminal. <b>Bereich schließen</b> entfernt einen Bereich und gibt den Platz frei.</p>'),
    ("Dateiübertragung (SSH-Sitzungen)",
     '<p>Geben Sie in einer SSH-Sitzung <code>download</code> oder <code>upload</code> ein und drücken Sie <b>Enter</b>. OceanTerm fängt den Befehl ab und öffnet den Dateiübertragungsdialog, statt ihn an die Remote-Shell zu senden.</p>'
     '<ul>'
     '<li>Der Dialog zeigt <b>lokale</b> und <b>Remote</b>-Dateilisten nebeneinander.</li>'
     '<li>Wählen Sie Dateien zum Übertragen; Fortschritt und Ergebnis jeder Aufgabe werden aufgelistet.</li>'
     '</ul>'),
    ("Einstellungen",
     '<p>Öffnen Sie <b>Einstellungen</b> über die Menüschaltfläche:</p>'
     '<ul>'
     '<li><b>Basis</b>: Sprache (System folgen oder eine von neun wählen), Monospace-Schriftart und Schriftgröße.</li>'
     '<li><b>Theme</b>: Terminal-Farbschema mit Live-Vorschau.</li>'
     '</ul>'
     '<p>Sprachänderungen werden nach einem Neustart der App wirksam.</p>'),
    ("Tastenkürzel",
     '<table border="1" cellpadding="6" cellspacing="0">'
     '<tr><th>Aktion</th><th>macOS</th><th>Windows / Linux</th></tr>'
     '<tr><td>Vergrößern / Verkleinern</td><td>⌘ + = / -</td><td>Strg + = / -</td></tr>'
     '<tr><td>Zoom zurücksetzen</td><td>⌘ + 0</td><td>Strg + 0</td></tr>'
     '<tr><td>Auswahl kopieren</td><td>⌘C</td><td>Strg+C (bei Auswahl)</td></tr>'
     '<tr><td>Einfügen</td><td>⌘V</td><td>Strg+V</td></tr>'
     '<tr><td>Remote-Befehl abbrechen</td><td>⌃C</td><td>Strg+C (ohne Auswahl)</td></tr>'
     '<tr><td>Nach oben / unten scrollen</td><td>Strg+Pos1 / Strg+Ende</td><td>Strg+Pos1 / Strg+Ende</td></tr>'
     '<tr><td>Kontextmenü</td><td>Rechtsklick</td><td>Rechtsklick</td></tr>'
     '</table>'),
    ("Hinweise zur App-Store-Version",
     '<p>Die Mac-App-Store-Version läuft in einer <b>Sandbox</b>. Das lokale Terminal kann Ihre Shell-Startdateien (<code>~/.zshrc</code>, <code>~/.bashrc</code> …) nicht lesen und verwendet eine eingeschränkte Shell — SSH-Verbindungen sind nicht betroffen.</p>'),
    ("Tipps",
     '<ul>'
     '<li>Gruppieren Sie Geräte in der Geräteliste für große Bestände.</li>'
     '<li>Benennen Sie Tabs per Doppelklick um, damit lange Sitzungen leicht zu finden sind.</li>'
     '<li>Nutzen Sie Teilungen, um Logs in einem Bereich zu verfolgen und in einem anderen zu arbeiten.</li>'
     '</ul>'),
]

T["ru"] = [
    ("Главное окно",
     '<img src="img/main_window.png"><br>'
     '<ul>'
     '<li><b>Кнопка меню</b> (слева вверху): открывает настройки, список устройств и эту справку.</li>'
     '<li><b>Вкладки</b>: каждая вкладка — это терминальная сессия. Синяя вкладка активна.</li>'
     '<li>Кнопка <b>+</b>: открывает новую вкладку локального терминала.</li>'
     '<li><b>Область терминала</b>: вывод и ввод активной сессии.</li>'
     '</ul>'),
    ("Подключение к устройству",
     '<ul>'
     '<li>Откройте <b>список устройств</b> через кнопку меню и щёлкните устройство, чтобы открыть SSH-сессию в новой вкладке.</li>'
     '<li>Чтобы добавить устройство, укажите <b>имя, имя пользователя, адрес хоста, порт</b> (по умолчанию 22), <b>группу</b> и способ аутентификации — <b>пароль</b> или <b>закрытый ключ</b> — затем сохраните.</li>'
     '<li>Вкладка <b>локального терминала</b> запускает оболочку на этом компьютере. Она открывается при запуске и по кнопке <b>+</b>.</li>'
     '</ul>'),
    ("Вкладки",
     '<ul>'
     '<li>Щёлкните вкладку для переключения; <b>×</b> закрывает её. Закрытие последней вкладки открывает новый локальный терминал.</li>'
     '<li><b>Дважды щёлкните</b> по названию вкладки, чтобы переименовать её.</li>'
     '<li><b>Перетащите</b> вкладку для изменения порядка — она следует за курсором, а синяя линия показывает место вставки.</li>'
     '<li>Когда вкладки не помещаются, меню <b>≡</b> показывает скрытые; щелчок выводит их вперёд.</li>'
     '</ul>'
     '<img src="img/tabs_strip.png">'
     '<p><i>' + DRAG_HINT["ru"] + '</i></p>'),
    ("Работа в терминале",
     '<ul>'
     '<li>Текст отображается в выбранной теме. Прокручивайте историю <b>колесом мыши</b>; ввод или нажатие клавиши возвращает к низу. <b>Ctrl+Home</b> / <b>Ctrl+End</b> переходят в начало / конец.</li>'
     '<li><b>Выделяйте</b> текст перетаскиванием — выделение идёт целыми строками. Копируйте сочетанием клавиш.</li>'
     '<li><b>Правый клик</b> открывает контекстное меню: Копировать, Вставить, Горизонтальное разделение, Вертикальное разделение, Закрыть панель.</li>'
     '<li>Вставка ограничена 64 КБ текста за раз.</li>'
     '</ul>'),
    ("Разделённые панели",
     '<p>Нажмите <b>правой кнопкой</b> в терминале и выберите <b>Горизонтальное разделение</b> или <b>Вертикальное разделение</b>. Каждая панель — независимый терминал. <b>Закрыть панель</b> убирает её и возвращает место.</p>'),
    ("Передача файлов (SSH-сессии)",
     '<p>В SSH-сессии введите <code>download</code> или <code>upload</code> и нажмите <b>Enter</b>. OceanTerm перехватит команду и откроет диалог передачи файлов вместо отправки в удалённую оболочку.</p>'
     '<ul>'
     '<li>Диалог показывает списки файлов <b>локальные</b> и <b>удалённые</b> рядом.</li>'
     '<li>Выберите файлы для передачи; прогресс и результат каждой задачи отображаются.</li>'
     '</ul>'),
    ("Настройки",
     '<p>Откройте <b>Настройки</b> через кнопку меню:</p>'
     '<ul>'
     '<li><b>Основные</b>: язык (системный или один из девяти), моноширинный шрифт и размер.</li>'
     '<li><b>Тема</b>: цветовая схема терминала с предварительным просмотром.</li>'
     '</ul>'
     '<p>Смена языка применяется после перезапуска приложения.</p>'),
    ("Горячие клавиши",
     '<table border="1" cellpadding="6" cellspacing="0">'
     '<tr><th>Действие</th><th>macOS</th><th>Windows / Linux</th></tr>'
     '<tr><td>Увеличить / уменьшить</td><td>⌘ + = / -</td><td>Ctrl + = / -</td></tr>'
     '<tr><td>Сбросить масштаб</td><td>⌘ + 0</td><td>Ctrl + 0</td></tr>'
     '<tr><td>Копировать выделенное</td><td>⌘C</td><td>Ctrl+C (при выделении)</td></tr>'
     '<tr><td>Вставить</td><td>⌘V</td><td>Ctrl+V</td></tr>'
     '<tr><td>Прервать удалённую команду</td><td>⌃C</td><td>Ctrl+C (без выделения)</td></tr>'
     '<tr><td>Прокрутка вверх / вниз</td><td>Ctrl+Home / Ctrl+End</td><td>Ctrl+Home / Ctrl+End</td></tr>'
     '<tr><td>Контекстное меню</td><td>Правый клик</td><td>Правый клик</td></tr>'
     '</table>'),
    ("Примечания к версии App Store",
     '<p>Версия для Mac App Store работает в <b>песочнице</b>. Локальный терминал не может читать файлы запуска оболочки (<code>~/.zshrc</code>, <code>~/.bashrc</code> и т.д.) и использует ограниченную оболочку — SSH-подключения не затронуты.</p>'),
    ("Советы",
     '<ul>'
     '<li>Группируйте устройства в списке для удобной работы с большими inventories.</li>'
     '<li>Переименовывайте вкладки (двойной щелчок), чтобы отличать долгие сессии.</li>'
     '<li>Используйте разделение, чтобы следить за логами в одной панели и работать в другой.</li>'
     '</ul>'),
]

T["ja"] = [
    ("メインウィンドウ",
     '<img src="img/main_window.png"><br>'
     '<ul>'
     '<li><b>メニューボタン</b>（左上）：設定、デバイス一覧、このヘルプを開きます。</li>'
     '<li><b>タブ</b>：各タブは1つのターミナルセッションです。青いタブがアクティブです。</li>'
     '<li><b>+</b> ボタン：新しいローカルターミナルタブを開きます。</li>'
     '<li><b>ターミナル領域</b>：アクティブなセッションの出力表示と入力。</li>'
     '</ul>'),
    ("デバイスへの接続",
     '<ul>'
     '<li>メニューボタンから<b>デバイス一覧</b>を開き、デバイスをクリックすると新しいタブで SSH セッションが開きます。</li>'
     '<li>デバイス追加時は<b>名前、ユーザー名、ホストアドレス、ポート</b>（既定 22）、<b>グループ</b>、認証方式——<b>パスワード</b>または<b>秘密鍵</b>——を入力して保存します。</li>'
     '<li><b>ローカルターミナル</b>タブはこのコンピューター上でシェルを実行します。起動時に既定で開き、<b>+</b> ボタンからも追加できます。</li>'
     '</ul>'),
    ("タブ",
     '<ul>'
     '<li>タブをクリックで切り替え、<b>×</b> で閉じます。最後のタブを閉じると新しいローカルターミナルが開きます。</li>'
     '<li>タブラベルを<b>ダブルクリック</b>で名前変更できます。</li>'
     '<li>タブを<b>ドラッグ</b>すると左右に並べ替えられます——タブがカーソルに追従し、青い線がドロップ位置を示します。</li>'
     '<li>タブが多くて収まらない場合、<b>≡</b> メニューに隠れたタブが一覧表示され、クリックで前面に出ます。</li>'
     '</ul>'
     '<img src="img/tabs_strip.png">'
     '<p><i>' + DRAG_HINT["ja"] + '</i></p>'),
    ("ターミナルの操作",
     '<ul>'
     '<li>テキストは選択したテーマで描画されます。<b>マウスホイール</b>で履歴をさかのぼれます。入力やキー入力で最下部に戻ります。<b>Ctrl+Home</b> / <b>Ctrl+End</b> で先頭 / 末尾へジャンプします。</li>'
     '<li>ドラッグでテキストを<b>選択</b>——行単位のフロー選択です。コピーショートカットでクリップボードに入ります。</li>'
     '<li><b>右クリック</b>でコンテキストメニュー：コピー、貼り付け、水平分割、垂直分割、パネルを閉じる。</li>'
     '<li>貼り付けは1回あたり64KBまでです。</li>'
     '</ul>'),
    ("分割ペイン",
     '<p>ターミナル内で<b>右クリック</b>し、<b>水平分割</b>または<b>垂直分割</b>を選ぶとペインを分割できます。各ペインは独立したターミナルです。<b>パネルを閉じる</b>でペインを削除し、スペースを戻します。</p>'),
    ("ファイル転送（SSH セッション）",
     '<p>SSH セッションで <code>download</code> または <code>upload</code> と入力して <b>Enter</b> を押します。OceanTerm はコマンドを傍受し、リモートシェルに送らずファイル転送ダイアログを開きます。</p>'
     '<ul>'
     '<li>ダイアログには<b>ローカル</b>と<b>リモート</b>のファイル一覧が並んで表示されます。</li>'
     '<li>転送するファイルを選択すると、各タスクの進行状況と結果が一覧表示されます。</li>'
     '</ul>'),
    ("設定",
     '<p>メニューボタンから<b>設定</b>を開きます：</p>'
     '<ul>'
     '<li><b>基本</b>：言語（システムに従う、または9言語から選択）、等幅フォントとサイズ。</li>'
     '<li><b>テーマ</b>：ライブプレビュー付きのターミナル配色テーマ。</li>'
     '</ul>'
     '<p>言語の変更はアプリの再起動後に反映されます。</p>'),
    ("キーボードショートカット",
     '<table border="1" cellpadding="6" cellspacing="0">'
     '<tr><th>操作</th><th>macOS</th><th>Windows / Linux</th></tr>'
     '<tr><td>拡大 / 縮小</td><td>⌘ + = / -</td><td>Ctrl + = / -</td></tr>'
     '<tr><td>ズームをリセット</td><td>⌘ + 0</td><td>Ctrl + 0</td></tr>'
     '<tr><td>選択範囲をコピー</td><td>⌘C</td><td>Ctrl+C（選択時）</td></tr>'
     '<tr><td>貼り付け</td><td>⌘V</td><td>Ctrl+V</td></tr>'
     '<tr><td>リモートコマンドを中断</td><td>⌃C</td><td>Ctrl+C（選択なし）</td></tr>'
     '<tr><td>先頭 / 末尾へスクロール</td><td>Ctrl+Home / Ctrl+End</td><td>Ctrl+Home / Ctrl+End</td></tr>'
     '<tr><td>コンテキストメニュー</td><td>右クリック</td><td>右クリック</td></tr>'
     '</table>'),
    ("App Store 版の注意",
     '<p>Mac App Store 版は<b>サンドボックス</b>内で動作します。ローカルターミナルはシェルの起動ファイル（<code>~/.zshrc</code>、<code>~/.bashrc</code> など）を読み込めず、制限されたシェルで動作します——SSH 接続には影響ありません。</p>'),
    ("ヒント",
     '<ul>'
     '<li>デバイス一覧でデバイスをグループ化すると、大量のホストを整理しやすくなります。</li>'
     '<li>タブをダブルクリックで名前を付けると、長いセッションを見分けやすくなります。</li>'
     '<li>分割を使えば、片方のペインでログを監視しながらもう片方で作業できます。</li>'
     '</ul>'),
]

T["it"] = [
    ("Finestra principale",
     '<img src="img/main_window.png"><br>'
     '<ul>'
     '<li><b>Pulsante menu</b> (in alto a sinistra): apre Impostazioni, l\'elenco dispositivi e questo aiuto.</li>'
     '<li><b>Schede</b>: ogni scheda è una sessione di terminale. La scheda blu è quella attiva.</li>'
     '<li>Pulsante <b>+</b>: apre una nuova scheda di terminale locale.</li>'
     '<li><b>Area terminale</b>: output e input della sessione attiva.</li>'
     '</ul>'),
    ("Connessione a un dispositivo",
     '<ul>'
     '<li>Apri l\'<b>elenco dispositivi</b> dal pulsante menu e fai clic su un dispositivo per aprire una sessione SSH in una nuova scheda.</li>'
     '<li>Per aggiungere un dispositivo compila <b>nome, nome utente, indirizzo host, porta</b> (22 predefinita), <b>gruppo</b> e un metodo di autenticazione — <b>password</b> o <b>chiave privata</b> — poi salva.</li>'
     '<li>Una scheda <b>terminale locale</b> esegue una shell su questo computer. Si apre per impostazione predefinita all\'avvio e tramite il pulsante <b>+</b>.</li>'
     '</ul>'),
    ("Schede",
     '<ul>'
     '<li>Fai clic su una scheda per passare ad essa; <b>×</b> la chiude. Chiudendo l\'ultima scheda si apre un nuovo terminale locale.</li>'
     '<li><b>Doppio clic</b> sull\'etichetta di una scheda per rinominarla.</li>'
     '<li><b>Trascina</b> una scheda per riordinarla — segue il cursore e una linea blu segna la posizione di rilascio.</li>'
     '<li>Quando le schede non stanno più, il menu <b>≡</b> elenca quelle nascoste; un clic le porta in primo piano.</li>'
     '</ul>'
     '<img src="img/tabs_strip.png">'
     '<p><i>' + DRAG_HINT["it"] + '</i></p>'),
    ("Uso del terminale",
     '<ul>'
     '<li>Il testo è visualizzato con il tema scelto. Scorri la cronologia con la <b>rotellina</b>; digitare o premere un tasto riporta in fondo. <b>Ctrl+Home</b> / <b>Ctrl+End</b> vanno all\'inizio / alla fine.</li>'
     '<li><b>Seleziona</b> il testo trascinando — selezione a scorrimento per righe. Copia con la scorciatoia di copia.</li>'
     '<li><b>Tasto destro</b> per il menu contestuale: Copia, Incolla, Divisione orizzontale, Divisione verticale, Chiudi pannello.</li>'
     '<li>L\'incolla è limitato a 64 KB di testo.</li>'
     '</ul>'),
    ("Pannelli divisi",
     '<p>Fai <b>clic destro</b> in un terminale e scegli <b>Divisione orizzontale</b> o <b>Divisione verticale</b>. Ogni pannello è un terminale indipendente. <b>Chiudi pannello</b> rimuove un pannello e ripristina lo spazio.</p>'),
    ("Trasferimento file (sessioni SSH)",
     '<p>In una sessione SSH digita <code>download</code> o <code>upload</code> e premi <b>Invio</b>. OceanTerm intercetta il comando e apre la finestra di trasferimento file invece di inviarlo alla shell remota.</p>'
     '<ul>'
     '<li>La finestra mostra gli elenchi file <b>locali</b> e <b>remoti</b> affiancati.</li>'
     '<li>Seleziona i file da trasferire; avanzamento ed esito di ogni attività sono elencati.</li>'
     '</ul>'),
    ("Impostazioni",
     '<p>Apri <b>Impostazioni</b> dal pulsante menu:</p>'
     '<ul>'
     '<li><b>Base</b>: lingua (segui il sistema o scegli tra nove), font monospace e dimensione.</li>'
     '<li><b>Tema</b>: tema colori del terminale con anteprima.</li>'
     '</ul>'
     '<p>Il cambio lingua ha effetto dopo il riavvio dell\'app.</p>'),
    ("Scorciatoie da tastiera",
     '<table border="1" cellpadding="6" cellspacing="0">'
     '<tr><th>Azione</th><th>macOS</th><th>Windows / Linux</th></tr>'
     '<tr><td>Ingrandisci / riduci</td><td>⌘ + = / -</td><td>Ctrl + = / -</td></tr>'
     '<tr><td>Reimposta zoom</td><td>⌘ + 0</td><td>Ctrl + 0</td></tr>'
     '<tr><td>Copia selezione</td><td>⌘C</td><td>Ctrl+C (con selezione)</td></tr>'
     '<tr><td>Incolla</td><td>⌘V</td><td>Ctrl+V</td></tr>'
     '<tr><td>Interrompi comando remoto</td><td>⌃C</td><td>Ctrl+C (senza selezione)</td></tr>'
     '<tr><td>Scorri all\'inizio / alla fine</td><td>Ctrl+Home / Ctrl+End</td><td>Ctrl+Home / Ctrl+End</td></tr>'
     '<tr><td>Menu contestuale</td><td>Tasto destro</td><td>Tasto destro</td></tr>'
     '</table>'),
    ("Note sulla versione App Store",
     '<p>La versione Mac App Store gira in <b>sandbox</b>. Il terminale locale non può leggere i file di avvio della shell (<code>~/.zshrc</code>, <code>~/.bashrc</code>…) e usa una shell limitata — le connessioni SSH non sono interessate.</p>'),
    ("Consigli",
     '<ul>'
     '<li>Raggruppa i dispositivi nell\'elenco per gestire grandi inventari.</li>'
     '<li>Rinomina le schede (doppio clic) per riconoscere facilmente le sessioni lunghe.</li>'
     '<li>Usa le divisioni per monitorare log in un pannello e lavorare in un altro.</li>'
     '</ul>'),
]

T["fi"] = [
    ("Pääikkuna",
     '<img src="img/main_window.png"><br>'
     '<ul>'
     '<li><b>Valikkopainike</b> (vasemmalla ylhäällä): avaa asetukset, laiteluettelon ja tämän ohjeen.</li>'
     '<li><b>Välilehdet</b>: jokainen välilehti on yksi pääteistunto. Sininen välilehti on aktiivinen.</li>'
     '<li><b>+</b>-painike: avaa uuden paikallisen päätevälilehden.</li>'
     '<li><b>Päätealue</b>: aktiivisen istunnon tuloste ja syöte.</li>'
     '</ul>'),
    ("Yhteys laitteeseen",
     '<ul>'
     '<li>Avaa <b>laiteluettelo</b> valikkopainikkeesta ja napsauta laitetta avataksesi SSH-istunnon uuteen välilehteen.</li>'
     '<li>Lisää laite syöttämällä <b>nimi, käyttäjätunnus, isäntäosoite, portti</b> (oletus 22), <b>ryhmä</b> ja todennusmenetelmä — <b>salasana</b> tai <b>yksityinen avain</b> — ja tallenna.</li>'
     '<li><b>Paikallinen pääte</b> -välilehti suorittaa komentotulkin tällä koneella. Se avautuu oletuksena käynnistyksessä ja <b>+</b>-painikkeella.</li>'
     '</ul>'),
    ("Välilehdet",
     '<ul>'
     '<li>Napsauta välilehteä vaihtaaksesi siihen; <b>×</b> sulkee sen. Viimeisen välilehden sulkeminen avaa uuden paikallisen päätteen.</li>'
     '<li><b>Kaksoisnapsauta</b> välilehden nimeä nimetäksesi sen uudelleen.</li>'
     '<li><b>Vedä</b> välilehteä järjestääksesi sitä — se seuraa kursoria ja sininen viiva osoittaa pudotuspaikan.</li>'
     '<li>Kun välilehdet eivät mahdu, <b>≡</b>-valikko listaa piilotetut; napsautus tuo ne eteen.</li>'
     '</ul>'
     '<img src="img/tabs_strip.png">'
     '<p><i>' + DRAG_HINT["fi"] + '</i></p>'),
    ("Päätteen käyttö",
     '<ul>'
     '<li>Teksti piirtyy valitulla teemalla. Vieritä historiaa <b>hiirellä</b>; kirjoittaminen tai näppäimen painaminen palaa alas. <b>Ctrl+Home</b> / <b>Ctrl+End</b> hyppää ylös / alas.</li>'
     '<li><b>Valitse</b> tekstiä vetämällä — valinta etenee rivipohjaisesti. Kopioi kopiointinäppäimellä.</li>'
     '<li><b>Oikea napsautus</b> avaa pikavalikon: Kopioi, Liitä, Vaakasuora jako, Pystysuora jako, Sulje paneeli.</li>'
     '<li>Liittäminen on rajoitettu 64 kt tekstiä kerralla.</li>'
     '</ul>'),
    ("Jaetut paneelit",
     '<p>Suorita <b>oikea napsautus</b> päätealueella ja valitse <b>Vaakasuora jako</b> tai <b>Pystysuora jako</b>. Jokainen paneeli on itsenäinen pääte. <b>Sulje paneeli</b> poistaa paneelin ja palauttaa tilan.</p>'),
    ("Tiedostonsiirto (SSH-istunnot)",
     '<p>SSH-istunnossa kirjoita <code>download</code> tai <code>upload</code> ja paina <b>Enter</b>-näppäintä. OceanTerm ottaa komennon haltuunsa ja avaa tiedostonsiirtoikkunan sen sijaan, että se menisi etäkuorelle.</p>'
     '<ul>'
     '<li>Ikkuna näyttää <b>paikalliset</b> ja <b>etä</b>-tiedostoluettelot rinnakkain.</li>'
     '<li>Valitse siirrettävät tiedostot; kunkin tehtävän edistyminen ja tulos listataan.</li>'
     '</ul>'),
    ("Asetukset",
     '<p>Avaa <b>Asetukset</b> valikkopainikkeesta:</p>'
     '<ul>'
     '<li><b>Perus</b>: kieli (seuraa järjestelmää tai valitse yhdeksästä), monospace-fontti ja koko.</li>'
     '<li><b>Teema</b>: päätteen väriteema live-esikatselulla.</li>'
     '</ul>'
     '<p>Kielenvaihto astuu voimaan sovelluksen uudelleenkäynnistyksen jälkeen.</p>'),
    ("Pikanäppäimet",
     '<table border="1" cellpadding="6" cellspacing="0">'
     '<tr><th>Toiminto</th><th>macOS</th><th>Windows / Linux</th></tr>'
     '<tr><td>Suurenna / pienennä</td><td>⌘ + = / -</td><td>Ctrl + = / -</td></tr>'
     '<tr><td>Nollaa zoomaus</td><td>⌘ + 0</td><td>Ctrl + 0</td></tr>'
     '<tr><td>Kopioi valinta</td><td>⌘C</td><td>Ctrl+C (valinta)</td></tr>'
     '<tr><td>Liitä</td><td>⌘V</td><td>Ctrl+V</td></tr>'
     '<tr><td>Keskeytä etäkomento</td><td>⌃C</td><td>Ctrl+C (ei valintaa)</td></tr>'
     '<tr><td>Vieritä ylös / alas</td><td>Ctrl+Home / Ctrl+End</td><td>Ctrl+Home / Ctrl+End</td></tr>'
     '<tr><td>Pikavalikko</td><td>Oikea napsautus</td><td>Oikea napsautus</td></tr>'
     '</table>'),
    ("Huomiot App Store -versiosta",
     '<p>Mac App Store -versio toimii <b>hiekkalaatikossa</b>. Paikallinen pääte ei voi lukea komentotulkin käynnistystiedostoja (<code>~/.zshrc</code>, <code>~/.bashrc</code> …) ja käyttää rajoitettua kuorta — SSH-yhteydet eivät ole vaarassa.</p>'),
    ("Vinkkejä",
     '<ul>'
     '<li>Ryhmittele laitteet luettelossa, jotta suuret laitekannat pysyvät siistinä.</li>'
     '<li>Nimeä välilehdet uudelleen (kaksoisnapsautus), jotta pitkät istunnot erottuvat.</li>'
     '<li>Käytä jakoja seurataksesi lokeja yhdessä paneelissa ja työskennelläksesi toisessa.</li>'
     '</ul>'),
]

# ---------------------------------------------------------------------------
# HTML template (wxHtmlWindow-safe subset)
# ---------------------------------------------------------------------------

TITLES = {
    "en": "OceanTerm User Manual", "zh_CN": "OceanTerm 使用手册",
    "zh_TW": "OceanTerm 使用手冊", "fr": "Manuel OceanTerm",
    "de": "OceanTerm-Benutzerhandbuch", "ru": "Руководство OceanTerm",
    "ja": "OceanTerm ユーザーマニュアル", "it": "Manuale utente OceanTerm",
    "fi": "OceanTerm-käyttöopas",
}

INTRO = {
    "en": "OceanTerm is a terminal application for SSH connections and local shells, with tabs, split panes and file transfer.",
    "zh_CN": "OceanTerm 是一款支持 SSH 连接和本地 Shell 的终端应用，具备标签页、分屏和文件传输功能。",
    "zh_TW": "OceanTerm 是一款支援 SSH 連線與本機 Shell 的終端機應用程式，具備分頁、分割視窗與檔案傳輸功能。",
    "fr": "OceanTerm est une application de terminal pour les connexions SSH et les shells locaux, avec onglets, panneaux fractionnés et transfert de fichiers.",
    "de": "OceanTerm ist eine Terminalanwendung für SSH-Verbindungen und lokale Shells, mit Tabs, geteilten Bereichen und Dateiübertragung.",
    "ru": "OceanTerm — терминальное приложение для SSH-подключений и локальных оболочек, с вкладками, разделёнными панелями и передачей файлов.",
    "ja": "OceanTerm は SSH 接続とローカルシェルに対応したターミナルアプリで、タブ、分割ペイン、ファイル転送を備えています。",
    "it": "OceanTerm è un'applicazione terminale per connessioni SSH e shell locali, con schede, pannelli divisi e trasferimento file.",
    "fi": "OceanTerm on terminaalisovellus SSH-yhteyksille ja paikallisille kuorille, välilehdillä, jaetuilla paneeleilla ja tiedostonsiirrolla.",
}

FOOTER = {
    "en": "OceanTerm — generated user manual", "zh_CN": "OceanTerm — 自动生成的使用手册",
    "zh_TW": "OceanTerm — 自動產生的使用手冊", "fr": "OceanTerm — manuel généré",
    "de": "OceanTerm — automatisch erstelltes Handbuch", "ru": "OceanTerm — автоматически созданное руководство",
    "ja": "OceanTerm — 自動生成ユーザーマニュアル", "it": "OceanTerm — manuale generato",
    "fi": "OceanTerm — automaattisesti luotu opas",
}

HTML_TEMPLATE = """<!DOCTYPE html>
<html>
<head>
<meta http-equiv="Content-Type" content="text/html; charset=utf-8">
<title>{title}</title>
</head>
<body>
<h1>{title}</h1>
<p>{intro}</p>
{sections}
<hr>
<p><i>{footer}</i></p>
</body>
</html>
"""

# Real screenshots placed at the end of selected sections (shared across
# languages — they show the actual UI).
SECTION_IMAGES = {
    1: "device_list.png",   # Connecting to a device
    4: "split_panes.png",   # Split panes
    5: "file_transfer.png", # File transfer
}

# ---------------------------------------------------------------------------
# Generation
# ---------------------------------------------------------------------------

def main():
    os.makedirs(IMG_DIR, exist_ok=True)
    for lang in LANGS:
        sections = []
        for idx, (title, body) in enumerate(T[lang]):
            body = body.replace("{lang}", lang)
            if idx in SECTION_IMAGES:
                body += f'<br><img src="img/{SECTION_IMAGES[idx]}">'
            sections.append(f"<h2>{title}</h2>\n{body}")
        html = HTML_TEMPLATE.format(
            title=TITLES[lang], intro=INTRO[lang],
            sections="\n".join(sections), footer=FOOTER[lang])
        with open(os.path.join(OUT_DIR, f"{lang}.html"), "w", encoding="utf-8") as f:
            f.write(html)

    print(f"Generated {len(LANGS)} manuals in {OUT_DIR}")


if __name__ == "__main__":
    main()
