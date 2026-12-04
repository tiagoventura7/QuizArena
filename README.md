# Quiz Arena

**🇵🇹 Português** · [🇬🇧 English](#english)

![Quiz Arena: pergunta no ecrã com votos em direto e o telemóvel de um participante](docs/images/hero.png)

Plugin FFGL (fonte) para **Resolume Arena / Avenue 7** que transforma o ecrã num **quiz ao vivo**, como o Slido no PowerPoint: o público lê o **código QR**, escreve o nome e responde **A, B ou C** no telemóvel. Tu crias as perguntas e controlas o quiz num **painel de controlo no browser**, e o Resolume mostra a pergunta, os votos, a resposta certa e a classificação.

Funciona em **Windows (64-bit)** e **macOS (Apple Silicon e Intel)**. Não precisa de internet, conta nem app: tudo corre dentro do plugin, na rede local.

- Servidor web embutido no plugin: página do participante e painel de controlo
- Perguntas com 2 ou 3 opções (A, B, C), resposta certa ou **sondagem** (sem resposta certa) e **temporizador** opcional
- Votos em direto com barras animadas, revelação da resposta certa, pontos com **bónus de rapidez** e **classificação**
- Controlo pelo painel **ou** pelo Resolume (MIDI, OSC, teclado, Companion)
- Vários quizzes guardados, exportação dos resultados em **CSV** (Excel)
- Temas escuro, claro e transparente (para pôr por cima de vídeo), cor de destaque à escolha
- Duas versões: **Quiz Arena** (parâmetros em inglês) e **Quiz Arena PT** (parâmetros em português)

## Como funciona

1. Arrasta **Sources → Quiz Arena PT** para um clip. O ecrã mostra o código QR e o endereço (ex. `192.168.1.50:8090`).
2. Clica em **Abrir painel** (parâmetro do plugin) — abre o painel de controlo no browser deste computador. Escreve as perguntas e marca a resposta certa (a letra fica verde). Tudo é guardado automaticamente.
3. O público lê o QR com a câmara do telemóvel, escreve o nome e fica à espera. Os nomes aparecem no ecrã.
4. Carrega em **Avançar** (no painel ou mapeado por MIDI): mostra a pergunta e abre a votação → **Avançar** de novo revela a resposta certa → **Avançar** passa à pergunta seguinte → no fim, a **classificação**.

Os telemóveis e o computador do Resolume têm de estar **na mesma rede** (o mesmo Wi-Fi ou router).

## Ecrãs

| Entrada (QR e participantes) | Pergunta com votos em direto |
|---|---|
| ![Ecrã de entrada com código QR e nomes dos participantes](docs/images/lobby.png) | ![Pergunta com barras de votos](docs/images/question.png) |
| **Resposta revelada** | **Classificação** |
| ![Resposta certa a verde](docs/images/reveal.png) | ![Classificação com os 10 primeiros](docs/images/leaderboard.png) |

Temas **Claro** e **Transparente** (por cima de vídeo, de uma câmara ou de outra camada):

![Tema claro e tema transparente](docs/images/themes.png)

## No telemóvel

Entrar com o nome → responder → ver se acertou e quantos pontos ganhou → classificação. A página adapta-se ao idioma do telemóvel (português ou inglês) e lembra-se do participante se ele fechar o browser.

![Quatro ecrãs do telemóvel: entrar, responder, resultado e classificação](docs/images/phones.png)

## Painel de controlo

Abre em `http://127.0.0.1:8090/admin` (botão **Abrir painel** no plugin).

![Painel de controlo com a pré-visualização do ecrã, os botões de controlo e o editor de perguntas](docs/images/admin.png)

- **No ecrã:** pré-visualização do que está a ser mostrado, com os votos em direto.
- **Avançar / Voltar**, **Abrir/Fechar votação**, **Revelar resposta**, **Pergunta seguinte**, **Entrada (QR)**, **Classificação**, **Esconder**.
- **Perguntas:** texto, opções A/B/C (a C é opcional), resposta certa (clica na letra), tempo (sem limite, 5 s … 5 min), *Sondagem* para perguntas sem resposta certa, **▶ Mostrar no ecrã** para saltar diretamente para qualquer pergunta, reordenar, duplicar e apagar.
- **Participantes:** pontos, respostas certas, remover alguém (ex. nome impróprio), repor respostas, remover todos, **exportar resultados (CSV)**.
- **Definições:** abrir a votação ao mostrar a pergunta, revelar automaticamente quando o tempo acaba, bónus de rapidez, pontos por resposta certa e gestão de ficheiros (novo quiz, abrir, guardar como, importar/exportar JSON).
- **Rede usada no código QR:** se o computador tiver várias placas de rede (Wi-Fi + cabo, VPN, máquinas virtuais), escolhe aqui a que o público usa.

![Lista de participantes com pontos](docs/images/admin-players.png)

**Usar o painel noutro dispositivo** (tablet, portátil do apresentador): define um **PIN do painel** no plugin e abre `http://<endereço-do-computador>:8090/admin` nesse dispositivo; o PIN é pedido uma vez. Sem PIN, o painel só abre no próprio computador do Resolume (os participantes nunca têm acesso).

## Parâmetros do plugin

| Grupo | Parâmetro | O que faz |
|---|---|---|
| Controlo | **Avançar** | Próximo passo: entrada → pergunta → revelar → pergunta seguinte → … → classificação |
| | **Voltar**, **Pergunta seguinte**, **Pergunta anterior** | Navegação |
| | **Revelar resposta**, **Abrir/fechar votação** | Controlo da pergunta atual |
| | **Mostrar entrada (QR)**, **Mostrar classificação**, **Esconder quiz** | Muda o ecrã |
| | **Abrir painel** | Abre o painel de controlo no browser |
| Ecrã | **Mostrar votos** | Em direto · Ao fechar votação · Ao revelar · Nunca |
| | **Números** | Percentagem · Votos · Ambos · Nenhum |
| | **QR nas perguntas** | Código QR pequeno ao lado das opções (para quem chega atrasado) |
| | **Tamanho classificação** | 3 a 16 nomes (mais de 8 → duas colunas) |
| | **Tamanho texto**, **Dicas para o operador** | |
| Estilo | **Tema** | Escuro · Claro · Transparente |
| | **Cor de destaque**, **Movimento do fundo**, **Fonte** | Qualquer fonte instalada (ex. `Montserrat Bold`) |
| Servidor | **Porta web** | 8090 por omissão |
| | **PIN do painel** | Permite usar o painel noutros dispositivos |
| | **Endereço público (opcional)** | Substitui o endereço do QR (ex. um nome de domínio ou túnel) |

Todos os botões podem ser mapeados por MIDI, OSC ou teclado no Resolume, e controlados pelo **Bitfocus Companion** / Stream Deck.

## Pontuação

Resposta certa = até **1000 pontos**: quem responde logo ganha 1000, quem responde no fim do tempo ganha 500 (sem temporizador conta uma janela de 30 s). Pode desligar-se o bónus de rapidez (todas as certas valem o mesmo) e mudar os pontos nas **Definições**. Os pontos só contam depois de **revelar** a resposta. Empates desempatam pelo número de certas e depois pela rapidez.

## Ficheiros

Os quizzes ficam em **Documentos/QuizArena** (`nome.json`, um por quiz). As respostas e os participantes ficam em `nome.session.json`, gravados a cada segundo: se o Resolume fechar a meio, ao reabrir o quiz continua onde estava. O formato é simples (ver [`examples/quiz-exemplo.json`](examples/quiz-exemplo.json)) e pode ser gerado noutros programas e importado no painel:

```json
{
  "title": "Quiz da Festa",
  "questions": [
    { "text": "Qual é o maior oceano?", "options": ["Atlântico", "Pacífico", "Índico"], "correct": 1, "time": 20 },
    { "text": "Gostou do jantar?", "options": ["Sim", "Não", ""], "correct": -1, "time": 0 }
  ]
}
```

`correct`: 0 = A, 1 = B, 2 = C, −1 = sondagem. `time`: segundos (0 = sem limite).

## Instalação

**Windows:** copia `QuizArena.dll` e/ou `QuizArena-PT.dll` para a pasta de efeitos extra do Resolume, por exemplo `Documentos\Resolume Arena\Extra Effects` (ou outra pasta definida em *Preferences → Video → FFGL plugin folders*). Reinicia o Resolume. Na primeira vez, o Windows pergunta se o Resolume pode aceitar ligações na rede: escolhe **Permitir** (redes privadas). Não é preciso o Visual C++ Redistributable.

**macOS:** copia `QuizArena.bundle` e/ou `QuizArena-PT.bundle` para `~/Documents/Resolume Arena/Extra Effects`. Se o macOS bloquear o plugin, corre no Terminal:
`xattr -dr com.apple.quarantine ~/Documents/Resolume\ Arena/Extra\ Effects/QuizArena*.bundle`
Quando o macOS perguntar se o Resolume pode aceitar ligações de entrada, escolhe **Permitir**.

No Resolume aparece em **Sources → Quiz Arena** (ou **Quiz Arena PT**).

## Rede e resolução de problemas

- **O telemóvel não abre a página:** confirma que está no mesmo Wi-Fi que o computador (não nos dados móveis), que a firewall permite o Resolume e que a rede não isola os clientes (algumas redes de hotel/convidados fazem isso — usa um router próprio).
- **O endereço no QR está errado** (VPN, máquina virtual, duas placas): escolhe a rede certa em *Rede usada no código QR* no painel, ou escreve o endereço em **Endereço público**.
- **"Servidor web: port 8090 busy":** outro programa usa a porta; muda a **Porta web** (ex. 8091).
- Vários clips/camadas com o Quiz Arena mostram **o mesmo quiz** (um servidor por computador) — útil para mostrar a pergunta num ecrã e a classificação noutro.
- O layout é 16:9; noutros formatos (vertical, LED ultrawide) fica centrado com o fundo a ocupar tudo.
- Testado com 400 telemóveis simulados em simultâneo (cada um faz um pedido pequeno por segundo): 0 erros, respostas em poucos milissegundos.
- Registo: `%TEMP%\QuizArena.log` (Windows) ou `~/Library/Logs/QuizArena.log` (macOS).

## Compilar

```sh
cmake -S . -B build -DQZ_BUILD_TESTS=ON
cmake --build build --config Release
```

O GitHub Actions compila para Windows (MSVC, x64) e macOS (universal arm64 + x86_64), corre os testes e publica a release quando se cria uma tag `v*`. `quiz_server` (com `-DQZ_BUILD_TESTS=ON`) corre o servidor web sem o Resolume, útil para mexer nas páginas em `web/`. As imagens desta página são geradas por `tools/docs/make_images.sh`.

---

<a id="english"></a>

## 🇬🇧 English

FFGL source plugin for **Resolume Arena / Avenue 7** that runs a **live audience quiz**, like Slido in PowerPoint: people scan the **QR code**, type their name and answer **A, B or C** on their phones. You write the questions and run the quiz from a **browser control panel**; Resolume shows the question, live votes, the correct answer and the leaderboard. Windows (64-bit) and macOS (Apple Silicon and Intel). No internet, account or app needed: the web server runs inside the plugin, on the local network.

**Quick start:** drop **Sources → Quiz Arena** on a clip → press **Open Control Panel** (opens `http://127.0.0.1:8090/admin`) → write the questions and click the correct letter → the audience scans the QR code → press **Advance** to show a question (voting opens), reveal the answer, move to the next one and finally show the leaderboard. Phones and the Resolume computer must be on the **same network**.

**Features:** 2 or 3 options per question, correct answer or poll (no correct answer), optional timer, live animated vote bars, reveal, speed-bonus scoring (1000 → 500 points), leaderboard (3–16 names), kick players, CSV export, several saved quizzes (`Documents/QuizArena/*.json`, import/export), crash-safe session file, dark / light / transparent themes, accent colour, any installed font, all controls mappable to MIDI / OSC / keyboard / Companion. The player page follows the phone language (English or Portuguese); the panel has a PT/EN switch.

**Parameters:** *Control* — Advance, Back, Next/Previous Question, Reveal Answer, Open/Close Voting, Show Lobby (QR), Show Leaderboard, Hide Quiz, Open Control Panel. *Display* — Show Votes (Live · After voting closes · On reveal · Never), Numbers (Percent · Votes · Both · None), QR On Questions, Leaderboard Size, Text Size, Operator Hints. *Look* — Theme, Accent Color, Background Motion, Font. *Server* — Web Port (8090), Panel PIN (lets the panel be used from a tablet or another computer; without a PIN it only opens on the Resolume computer), Join URL (overrides the address in the QR code).

**Install:** Windows — copy `QuizArena.dll` / `QuizArena-PT.dll` to `Documents\Resolume Arena\Extra Effects` and allow Resolume through the firewall (private networks) when asked. macOS — copy the `.bundle` files to `~/Documents/Resolume Arena/Extra Effects`; if blocked, run `xattr -dr com.apple.quarantine ~/Documents/Resolume\ Arena/Extra\ Effects/QuizArena*.bundle`, and allow incoming connections when asked.

**Troubleshooting:** phones must be on the same Wi-Fi (guest networks often isolate clients); pick the right network adapter in the panel or set *Join URL* if the QR shows the wrong address; change *Web Port* if 8090 is busy. Log: `%TEMP%\QuizArena.log` / `~/Library/Logs/QuizArena.log`.

## License / Licença

Código © Tiago Ventura. Bibliotecas de terceiros: ver [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
