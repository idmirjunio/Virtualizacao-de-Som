# KCM Virtualização de Som

Módulo independente para criar saídas e microfones virtuais no Plasma 6. O alvo do CMake e o identificador do KDE são `kcm_virtualizacao`. A compilação e o funcionamento não dependem do Controle de Som 3.1.

## Abrir no VS Code

Abra `KCM-Virtualizacao-de-Som.code-workspace`. O arquivo aponta para `/mnt/DADOS/VSCode/Virtualizacao-de-Som` e pode ficar na Área de Trabalho. Ao mover a pasta do projeto, ajuste `folders[0].path`.

Em **Terminal → Executar Tarefa**, escolha uma das tarefas do projeto.

| Tarefa | Resultado |
|---|---|
| KCM: compilar | Configura o CMake e gera o plugin em `build/bin/plasma/kcms/systemsettings/`. |
| KCM: testar | Compila e executa o CTest. Confira se algum teste foi ignorado. |
| KCM: abrir módulo compilado | Usa `kcmshell6` com o plugin local. É possível avaliar o formulário sem instalar. **Aplicar** grava a configuração do usuário. |
| KCM: instalar para este usuário | Executa os testes e instala o plugin, o script e o fragmento de política. |
| KCM: copiar workspace para a Área de Trabalho | Copia o arquivo para `$HOME/Desktop`, sem substituir uma cópia existente. |

## Compilar pelo terminal

São necessários C++20, CMake 3.22 ou posterior, ECM, Qt 6.6 ou posterior com Quick, Widgets, Concurrent e Test, KF6 CoreAddons, KCMUtils, I18n, Kirigami, GLib/GIO e WirePlumber 0.5 com Lua. Para o áudio, use PipeWire com as fábricas SPA de suporte e conversão de áudio. A sessão de teste completa também utiliza Python 3, PipeWire Pulse, `pactl`, `pw-dump`, `pw-link` e `pw-cat`.

O CMake prefere os cabeçalhos de desenvolvimento de WirePlumber 0.5. Em Linux com apenas a biblioteca `libwireplumber-0.5.so.0`, o projeto usa as declarações das funções públicas em `src/wpapi.h` e mantém os objetos da biblioteca opacos. A biblioteca acessa o PipeWire diretamente. Os comandos de diagnóstico externos ficam restritos aos testes.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$HOME/.local" -DKVIRT_USER_POLICY=ON -DBUILD_TESTING=ON
cmake --build build --parallel 3
ctest --test-dir build --output-on-failure
QT_PLUGIN_PATH="$PWD/build/bin" kcmshell6 kcm_virtualizacao
```

Para instalar no prefixo local configurado, use `cmake --install build` com a conta do usuário. O script fica em `~/.local/share/wireplumber/scripts/kvirt.lua` e o fragmento em `$XDG_CONFIG_HOME/wireplumber/wireplumber.conf.d/80-kvirt.conf`. O diretório padrão de configuração é `~/.config`. Com uma instalação local, inicie uma nova sessão para carregar a política. O KCM nunca reinicia o áudio. Para abrir o plugin instalado em um terminal, use `. build/prefix.sh` seguido de `kcmshell6 kcm_virtualizacao`. O Plasma precisa encontrar o diretório de plugins no ambiente da sessão para listar o módulo nas Configurações do Sistema.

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
- A lista de arquivos instalados pelo CMake fica em `build/install_manifest.txt`. Não remova configurações de outras aplicações.

## Verificação

O teste `cadastro-e-grafo` cobre 0..N, identidade, validação, concorrência, recuperação, conflitos, canais e mesclagem com `pw-config`. O teste `formulario` abre o plugin fora da tela e usa diretórios temporários. O teste `politica-wireplumber` executa a lógica Lua com Conf, State, Pod e Json do WirePlumber e placas simuladas. O teste `pipewire-isolado` cria os nós em cinco contextos reais do PipeWire sem abrir sockets.

O teste `sessao-completa` inicia servidores privados, sem monitores de hardware, e verifica criação em tempo real, persistência, silêncio, sinal por canal e remoção. Quando não há permissão para sockets Unix ou faltam utilitários, o CTest o marca como ignorado. Para executá-lo separadamente, use `ctest --test-dir build -R sessao-completa -V`.

A validação física continua necessária. Siga a matriz da seção 6 do [plano](PLANO-KCM.md), incluindo a placa 8×8, reconexão, troca externa de perfil com o KCM fechado e convivência com o mixer. Não considere a versão liberada antes de concluir esses ensaios.
