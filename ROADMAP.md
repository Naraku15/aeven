# Aeven — Roadmap Oficial

Navegador nativo Windows escrito em **Blood 0.0.26** + **D3D12/DirectWrite (`ui`)** + **WebView2 (C puro `COBJMACROS`)** + **SQLite (`bsqlite`)**.

## Fase 1 — v0.1 (Concluída)
- [x] Shell nativo Windows sem terminal (titlebar unificada, hit-test de abas, 4 temas: `BloodDark`, `ChromeDark`, `OledBlack`, `Light`)
- [x] 3 ícones full-bleed (`Eclipse`, `Garnet`, `Capillary`) com troca instantânea na janela/barra de tarefas e persistência
- [x] Motor **Aeven Shields** (`Off` / `Standard` / `Aggressive`) com bloqueio de rede + cosmetic CSS + hardening JS
- [x] Omnibox com bangs (`!g`, `!yt`, `!gh`, `!b`, `!ddg`) e sugestões de histórico/favoritos
- [x] New Tab Page nativa em D3D12 com atalhos e contador de bloqueios
- [x] Smart Tab Hibernation automática + sono manual (`Zz`) + fixar abas (`P`)
- [x] Nova Janela Privada isolada (sem gravar histórico/sessão/downloads no SQLite)
- [x] Persistência em SQLite (`history`, `bookmarks`, `site_shields`, `prefs`, `session_tabs`)

## Fase 2 — v0.2: Uso Diário Essencial (Concluída)
- [x] Favicons reais nas abas (`ICoreWebView2_15` + WIC `32x32 RGBA8`)
- [x] Seleção de texto por arrasto com mouse na barra de URL
- [x] Registro como navegador padrão no Windows (`HKCU` HTTP/HTTPS/HTML + `ms-settings:defaultapps` + CLI URL + single-instance `WM_COPYDATA`)
- [x] Reabrir aba fechada (`Ctrl+Shift+T`, pilha de até 25 abas por janela normal)
- [x] Buscar na página (`Ctrl+F`, barra nativa com Enter/Shift+Enter/Esc)
- [x] Zoom por aba (`Ctrl++` / `Ctrl+-` / `Ctrl+0`, `25%–500%`, badge clicável na toolbar)
- [x] Mute de aba (`Ctrl+M` + botão na aba/sidebar, sincronizado via `ICoreWebView2_8`)
- [x] Barra de favoritos (`Ctrl+Shift+B` + toggle nas Configurações, persistida em `prefs`)
- [x] Gerenciador de downloads nativo (`Ctrl+J` + botão `DL` na toolbar + `ICoreWebView2_4` + tabela `downloads` no SQLite + cancelar/abrir/mostrar na pasta/limpar)

## Fase 3 — v0.3: Shields 2.0 (Concluída)
- [x] Listas EasyList / EasyPrivacy completas em disco
- [x] Atualização de listas em 1 clique
- [x] Lista detalhada de domínios bloqueados por aba com allow/block individual

## Fase 4 — v0.4: Omnibox & Power User (Concluída)
- [x] Autocomplete inline/ao vivo (histórico + favoritos) com navegação por setas (`Up`/`Down`/`Tab`/`Enter`)
- [x] Abas verticais opcionais (toggle em Config + barra lateral de abas 220pt + titlebar arrastável + persistência em `prefs`)
- [x] Reordenar e agrupar abas (grupos coloridos colapsáveis, mover abas respeitando fixadas, atalhos `Ctrl+Shift+Left`/`Right`/`G`)
- [x] Ícone nativo do Aeven Shields na toolbar (contagem de bloqueios exibida ao clicar no painel, estilo Brave)
