# KCM Virtualização de Som

Módulo independente para criar saídas e microfones virtuais no Plasma 6. O alvo do CMake e o identificador do KDE são `kcm_virtualizacao`. A compilação e o funcionamento não dependem do Controle de Som 3.1.

## Instalar pelo VS Code

Abra a pasta do projeto no VS Code. Em **Terminal → Executar Tarefa**, escolha **KCM: instalar Release no sistema**. A tarefa de `.vscode/tasks.json` configura o CMake, compila em `build-release/` e roda o CTest. Apenas a instalação em `/usr` pede autenticação de administrador pelo Polkit. Confira se o CTest ignorou algum teste.

Reabra as **Configurações do Sistema** e selecione **Entrada e saída → Som 2.0**. Enquanto o subgrupo tiver apenas um módulo, o KDE abre **Virtualização de Som** diretamente. Pelo terminal, execute `systemsettings kcm_virtualizacao`. A instalação vale para todos os usuários e cada conta mantém seus próprios dispositivos virtuais. Na primeira instalação, inicie uma nova sessão para carregar a política do WirePlumber. A tarefa não reinicia o áudio.

### Depurar sem instalar

Use a extensão C/C++ da Microsoft e o GDB. **Ctrl+Shift+B** compila em `build-debug/`. Selecione **KCM: depurar módulo** e pressione **F5** para abrir o plugin local com o `kcmshell6`. Um ponto de parada em `setButtons(Apply)` em `kcm/module.cpp` fica pendente até o KDE carregar o plugin. O botão **Aplicar** grava a configuração real do usuário.

Use **KCM: depurar cadastro e grafo** para depurar os testes de C++ ou execute a tarefa **KCM: testar Debug** para rodar o CTest.

## Compilar pelo terminal

São necessários C++20, CMake 3.22 ou posterior, ECM, Qt 6.6 ou posterior com Quick, Widgets, Concurrent e Test, KF6 CoreAddons, KCMUtils, I18n, Kirigami, GLib/GIO e WirePlumber 0.5 com Lua. Para o áudio, use PipeWire com as fábricas SPA de suporte e conversão de áudio. A sessão de teste completa também utiliza Python 3, PipeWire Pulse, `pactl`, `pw-cli`, `pw-link` e `pw-cat`.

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
