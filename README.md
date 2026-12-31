# KCM Virtualização de Som

Módulo independente para criar saídas e microfones virtuais e analisar placas de som no Plasma 6. O alvo do CMake e o identificador do KDE são `kcm_virtualizacao`. A compilação e o funcionamento não dependem do Controle de Som 3.1.

## Instalar pelo VS Code

Abra a pasta do projeto no VS Code. Em **Terminal → Executar Tarefa**, escolha **KCM: instalar Release no sistema**. A tarefa de `.vscode/tasks.json` configura o CMake, compila em `build-release/` e roda o CTest. Apenas a instalação em `/usr` pede autenticação de administrador pelo Polkit. Confira se o CTest ignorou algum teste.

Reabra as **Configurações do Sistema** e selecione **Entrada e saída → Som 2.0**. Enquanto o subgrupo tiver apenas um módulo, o KDE abre **Virtualização de Som** diretamente. Pelo terminal, execute `systemsettings kcm_virtualizacao`. A instalação vale para todos os usuários e cada conta mantém seus próprios dispositivos virtuais. Na primeira instalação, inicie uma nova sessão para carregar a política do WirePlumber. A tarefa não reinicia o áudio.

### Depurar sem instalar

Use a extensão C/C++ da Microsoft e o GDB. **Ctrl+Shift+B** compila em `build-debug/`. Selecione **KCM: depurar módulo** e pressione **F5** para abrir o plugin local com o `kcmshell6`. Um ponto de parada em `setButtons(Apply)` em `kcm/module.cpp` fica pendente até o KDE carregar o plugin. O botão **Aplicar** grava a configuração real do usuário.

Use **KCM: depurar cadastro e grafo** para depurar os testes de C++ ou execute a tarefa **KCM: testar Debug** para rodar o CTest.

## Compilar pelo terminal

São necessários C++20, CMake 3.22 ou posterior, ECM, Qt 6.6 ou posterior com Quick, Quick Controls 2, Quick Dialogs, Widgets, Concurrent e Test, KF6 CoreAddons, KCMUtils, I18n, Kirigami, ALSA (libasound e cabeçalhos Linux), GLib/GIO e WirePlumber 0.5 com Lua. Para o áudio, use PipeWire com as fábricas SPA de suporte e conversão de áudio. A sessão de teste completa também utiliza Python 3, PipeWire Pulse, `pactl`, `pw-cli`, `pw-link` e `pw-cat`.

O CMake prefere os cabeçalhos de desenvolvimento de WirePlumber 0.5. Em Linux com apenas a biblioteca `libwireplumber-0.5.so.0`, o projeto usa as declarações das funções públicas em `src/wpapi.h` e mantém os objetos da biblioteca opacos. A biblioteca acessa o PipeWire diretamente. Os comandos de diagnóstico externos ficam restritos aos testes.

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr -DKDE_INSTALL_USE_QT_SYS_PATHS=ON \
  -DKVIRT_USER_POLICY=OFF -DBUILD_TESTING=ON &&
cmake --build build-release --parallel 3 &&
ctest --test-dir build-release --output-on-failure --no-tests=error &&
pkexec /usr/bin/cmake --install "$PWD/build-release"
```

O plugin fica em `$(qtpaths6 --plugin-dir)/plasma/kcms/systemsettings/`. O CMake instala a categoria `som20` em `/usr/share/systemsettings/categories/settings-som20.desktop`, o arquivo de menu em `/usr/share/applications/` e a política em `/usr/share/wireplumber/`. Confira o registro do módulo com `systemsettings --list | grep kcm_virtualizacao`.

## Análises e Verificações

Selecione uma placa física na segunda aba. O resumo mostra os canais de saída e de entrada, os pares estéreo confirmados e as verificações pendentes. Quando falta uma leitura atual, a tela identifica os valores declarados pela placa. As 69 leituras e análises passivas se atualizam automaticamente, mesmo sem cadastro de virtuais. Elas consultam o grafo local, os controles ALSA, `/proc/asound` e `/sys/class/sound`. Abrir a aba ou atualizar o inventário não abre PCMs nem pede autorização administrativa.

### Testar tudo

1. Clique em **Testar tudo** para atualizar a placa e revisar as etapas, a duração estimada e os dispositivos. Se houver áudio em uso, pause os aplicativos e atualize a análise. Um servidor personalizado ou uma recuperação pendente também bloqueia os ensaios.
2. Marque **Incluir testes de captura** se quiser examinar as entradas. A opção começa desmarcada em cada revisão. O KCM não grava amostras de áudio. Por padrão, o lote reaproveita resultados válidos da mesma placa, configuração, direção, canais e rota. **Refazer todos os testes** repete as verificações compatíveis com a seleção.
3. **Iniciar** autoriza o lote uma vez. O progresso e o botão **Parar e restaurar** continuam visíveis ao trocar de aba. Cada etapa salva seus resultados, inclusive quando uma etapa posterior falha. Para retomar, revise o lote novamente.

O **054** mostra os PCMs declarados pelo driver, os canais anunciados pelo PipeWire e as associações medidas. Quando falta a associação de um conversor HDA, **Testar tudo** pode verificar os PCMs candidatos um de cada vez. O KCM compara o avanço do fluxo com o identificador e o intervalo de canais do conversor. A quantidade de canais anunciada sozinha não comprova a ligação. A medição fica no histórico e pode ser reutilizada com a mesma placa e configuração. A descoberta de entradas exige autorização de captura.

O lote cobre até dez itens em sete etapas, incluindo a descoberta do 054 quando necessária. Uma única negociação verifica canais, taxas, profundidade e formatos (053, 056–058). O KCM escolhe os parâmetros por PCM e uma taxa comum entre 48, 44,1 e 96 kHz. Em seguida testa, quando aplicável, conversores simultâneos (012), reprodução e captura juntas (050), concorrência de PCMs (055), sincronismo (059) e estabilidade (088). Os fluxos de saída são silenciosos. A comparação de avanço dos fluxos no item 059 é parcial e pode voltar a aparecer como pendência.

### Verificações manuais e detalhes

Em **Verificações manuais**, escolha uma etapa por vez para escuta, conferência de conectores ou alterações temporárias de hardware. Use volume baixo. O lote não inicia verificações guiadas nem aciona o auxiliar HDA. **Aplicar** continua exclusivo do cadastro.

No **015**, confira os conectores analógicos físicos e selecione a quantidade de 1 a 256. Essa contagem alimenta a coluna **Confirmado** do item **100**. Use **Pular** se não puder conferir.

As 21 verificações guiadas usam opções sem resposta pré-selecionada. Em testes de ordem, marque onde ouviu cada bipe. No estéreo, escolha **Esquerda**, **Direita**, **Ambos os lados**, **Silêncio** ou **Não sei**. Quando os canais tocam juntos, selecione a quantidade de bipes por saída. Nos testes com tons externos, selecione a frequência aplicada a cada entrada. Os itens **049**, **081** e **082** também permitem identificar os contatos físicos por canal.

O sistema compara as escolhas com a sequência emitida ou a frequência medida e mostra o resultado por canal após o registro. Uma dúvida ou divergência mantém a análise parcial. Nos itens **029**, **087** e **089**, as opções documentam a fonte ou a ligação usada. Elas sozinhas não confirmam a medição.

Em **Ver detalhes**, três leituras dos conectores são automáticas.

- **017** mostra a posição de cada conector analógico externo declarada pelo codec HDA.
- **018** mostra a cor e a função originais e, separadamente, a direção configurada no pino.
- **020** mostra o estado atual de cada sensor ALSA. O módulo sinaliza um ciclo quando observa o mesmo sensor passar de desconectado a conectado e voltar a desconectado. Conexões rápidas entre duas leituras podem passar despercebidas. Se o sensor estiver ausente ou ilegível, a presença fica desconhecida. Controles do tipo **Phantom Jack** não informam se há um plugue conectado.

Dados incompletos nesses itens não geram perguntas. Os identificadores **090** e **091** foram retirados do catálogo sem renumerar os demais. As respostas antigas desses cinco itens permanecem no histórico local e são ignoradas nas análises e nos relatórios atuais.

Nos testes de escuta, ajuste **Volume dos bipes** antes ou durante o teste. O nível começa em −40 dBFS e vai de −60 a −20 dBFS, sem alterar o volume do sistema. Por padrão a sequência toca uma vez. Marque **Repetir a sequência com pausas** para escolher de 2 a 10 execuções no total e pausas de 1 a 5 segundos. A ordem se mantém. Responda considerando uma única execução. A repetição admite até 120 segundos de áudio ou 9,5 segundos se o teste usar o auxiliar HDA. Use **Parar e restaurar** para interromper. Os pulsos de medição dos itens 087 e 089 mantêm nível e duração fixos.

Em **Ver detalhes**, consulte o último lote e o catálogo de 106 itens em 12 grupos. Busque por número, pino, PCM ou canal e use **Revisar etapa** para um teste individual. A tabela técnica separa as três fontes de informação.

- **Declarado** conta conectores externos, funções de conversão analógicas e a largura que o hardware anuncia. Os modos alternativos USB não se somam.
- **Agora** mostra os caminhos selecionados sem mute total e os canais de interfaces completas no perfil atual. Uma rota selecionada ainda depende de sinal e da conferência do conector.
- **Confirmado** exige evidência na configuração compatível. Um traço significa desconhecido. As rotas candidatas do item 014 são estimativas. A ordem, a independência elétrica e o sincronismo exigem verificações próprias.

Em **Exportar relatório**, escolha texto ou JSON. O relatório omite respostas pessoais, séries conhecidas e caminhos pessoais. Confira o arquivo antes de compartilhá-lo. O histórico local em `$XDG_STATE_HOME/kcm_virtualizacao/analyses/` guarda resultados e mapas por placa, sem amostras de áudio. A ação de apagar o histórico fica no mesmo menu. Ela preserva eventuais registros de recuperação.

### Ensaios HDA opcionais

O padrão é `KVIRT_HDA_HELPER=OFF`. A opção `-DKVIRT_HDA_HELPER=ON` compila o auxiliar experimental e sua ação Polkit para instalação pelo CMake. Apenas o auxiliar usa `pkexec`. A janela e os PCMs permanecem na conta do usuário. A ação aceita um conjunto limitado de mudanças de direção, atenuação e mute em um único codec HDA PCI. Não recebe comandos, caminhos ou valores livres. Recusa pinos com polarização ou estado de saída não suportado. Retire as fontes externas antes de escolher uma direção de saída.

O auxiliar registra os campos em `/run/kvirt-hda-<chave>.json` antes de escrever. Ao perder o cliente ou atingir o prazo de 12 segundos, ele tenta restaurar e reler os campos. Uma divergência ou perda de identidade mantém o registro. **Rever recuperação** exige a mesma placa e nova autorização. Não apague o arquivo para contornar uma pendência. Consulte a [documentação do kernel sobre codecs HDA](https://docs.kernel.org/sound/hd-audio/notes.html) para as diferenças entre o estado do codec e o cache do driver.

### Limites da validação

O catálogo descreve o critério completo de cada item. Ainda há verificações parciais. A busca de rotas usa as conexões e seleções HDA com orçamento limitado. Não esgota combinações de perfil, formato, taxa e relógio. Os itens 087 e 089 usam um retorno físico de linha 1:1. Em duas passagens separadas por pelo menos 2,5 segundos, conforme a quantidade de canais, calculam o tempo até o limiar e o nível RMS relativo em dB. O atraso inclui os buffers de software. Um retorno ausente, saturado ou abaixo do ruído fica inconclusivo. Os ensaios não certificam vazamento, deriva física ou sincronismo de amostras. Os controles de microfone e a persistência no boot não são modificados.

A suíte `lotes-de-analise` simula negociação, consentimento, falhas, cancelamento, retomada e validade dos resultados por perfil. A suíte `analises-e-recuperacao` verifica a distribuição de 69 análises automáticas, 16 testes com autorização e 21 verificações guiadas, a topologia simulada ALC662, os mapas 8×8, as variantes de 5.1, a remoção da placa, os buffers de 9 e 64 canais, USB, falhas de fluxo, frequências e retornos sintéticos, histórico e reversão em memória. `formulario` também cobre a troca de abas em 720×610 e 390×610 e a abertura dos diálogos sem iniciar ensaios. Ainda é necessária uma bancada com escuta, captura autorizada, retorno de linha e conferência dos registros HDA após interrupções. Valide também uma placa com arquitetura diferente. A simulação não comprova os resultados físicos da placa do usuário.

## Retask

Na terceira aba, selecione a placa física e combine **Reprodução** e **Captura**. O perfil físico atual da placa continua visível. Trocar a proposta de ligação só consulta dados. Selecione um canal para localizar o conector ou um conector para destacar todos os seus canais. Use **Mais ligações** para continuar a busca de variantes.

- **Anunciado** indica canais descritos pelo PipeWire ou pela interface USB. Sem um mapa físico, os canais ainda aparecem e os contatos ficam **A identificar**.
- **Calculado** indica uma proposta baseada nas rotas HDA. Compare as ligações antes de conectar os cabos. Jacks que repetem um par de canais não aumentam o número de sinais independentes. Três pares em vários PCMs ainda exigem comprovação da ordem, da simultaneidade e do sincronismo.
- **Ver análises necessárias** mostra as pendências da seleção. Se houver mais de um PCM possível, **Testar tudo** apresenta os candidatos e começa pelo 054. As etapas seguintes usam somente os PCMs da ligação identificada. Se a dúvida persistir, o lote informa o motivo e interrompe as etapas dependentes. Se o perfil inclui entradas, a revisão exige autorização de captura. Ao voltar, a ligação continua selecionada. Os resultados de cada direção valem para a placa, configuração e rota examinadas. A conferência guiada permite registrar os contatos na ordem dos canais.

Revise os PCMs, os pinos e o sentido de cada sinal antes de autorizar um ensaio. A captura exige consentimento próprio. O ensaio 030 usa o auxiliar HDA opcional para testar direções temporárias, inclusive misturando entradas e saídas. O auxiliar restaura e confere o estado anterior. O KCM não mantém o arranjo ativo na sessão nem o reaplica no próximo login.

A sonda negocia os parâmetros por PCM. Seu limite de segurança é de 256 canais por direção numa sessão. O detector usado nos itens 042, 049 e 085 distingue até oito frequências simultâneas. **Teste indisponível** indica uma limitação do ensaio. Testar grupos em momentos diferentes não comprova a operação conjunta.

## Vínculos e áudio

1. Escolha o tipo virtual, o nome e o formato mono ou estéreo. O tipo é fixo.
2. Deixe a seleção de placas vazia ou escolha uma ou mais placas ALSA. Vários virtuais podem compartilhar a mesma placa. O identificador usa a série e, quando ausente, o caminho do barramento. Placas sem identificador estável ficam fora da seleção. Uma colisão resulta em conflito.
3. Conclua a edição. Ao aplicar, confira o aviso de interrupção. A troca de perfil pode desfazer ligações que outros programas mantinham com a placa.
4. A política solicita `pro-audio` para as placas com vínculos habilitados e corrige trocas externas. O KCM compara as interfaces do perfil com os nós da placa, as contagens de canais, as posições anunciadas e os índices das portas. As entradas e saídas físicas são listadas individualmente. Monitores não contam como entradas. A confirmação é baseada no que o driver expõe ao PipeWire.
5. O vínculo não liga sinais automaticamente. Para gravar uma saída em um microfone, conecte explicitamente as portas de monitor da saída às entradas do microfone em um roteador de áudio. Sem ligação, o microfone fornece silêncio.
6. Ao remover o último vínculo ativo, o WirePlumber tenta restaurar o perfil registrado. Se a placa estiver ausente, a tentativa fica pendente para a reconexão.

A política é corretiva. Outras aplicações ainda podem solicitar uma troca de perfil, com possível interrupção até a correção. Se o perfil, a política, uma interface ou uma porta estiver indisponível, consulte o diagnóstico do vínculo. O estado pendente preserva as definições. **Restaurar versão anterior** carrega um rascunho que precisa ser aplicado.

## Persistência e recuperação

- O cadastro fica em `$XDG_CONFIG_HOME/pipewire/pipewire.conf.d/80-kcm-virtualizacao.conf`. A lista de vínculos usa o UUID do virtual e não guarda IDs de sessão.
- A revisão anterior e as identidades necessárias para terminar exclusões ficam em `$XDG_CONFIG_HOME/kcm_virtualizacao/`. Um arquivo alterado por outro processo exige recarregamento.
- O perfil anterior de cada placa fica no estado do WirePlumber, com o nome `kvirt-previous-profiles`. Antes de desinstalar, desvincule as placas com elas conectadas, aplique e verifique a restauração. Remova os virtuais pelo KCM se não quiser que o PipeWire os recrie.
- A lista de arquivos instalados pelo CMake fica em `build-release/install_manifest.txt`. Não remova configurações de outras aplicações.

## Verificação

O teste `cadastro-e-grafo` cobre 0..N, identidade, validação, concorrência, recuperação, conflitos, canais e mesclagem com `pw-config`. O teste `formulario` abre o plugin fora da tela e usa diretórios temporários. O teste `politica-wireplumber` executa a lógica Lua com Conf, State, Pod e Json do WirePlumber e placas simuladas. O teste `pipewire-isolado` cria os nós em cinco contextos reais do PipeWire sem abrir sockets.

O teste `sessao-completa` inicia servidores privados, sem monitores de hardware, e verifica criação em tempo real, persistência, silêncio, sinal por canal e remoção. Quando não há permissão para sockets Unix ou faltam utilitários, o CTest o marca como ignorado. Para executá-lo separadamente, use `ctest --test-dir build-release -R sessao-completa -V`.

A validação física continua necessária. Siga a matriz da seção 6 do [plano](PLANO-KCM.md), incluindo a placa 8×8, reconexão, troca externa de perfil com o KCM fechado e convivência com o mixer. Não considere a versão liberada antes de concluir esses ensaios.
