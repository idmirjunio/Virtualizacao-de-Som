# Virtualização de Som para o KDE Plasma 6

**Plano de implementação do módulo `kcm_virtualizacao`**

O usuário cria uma saída ou um microfone virtual nas Configurações do Sistema, clica em **Aplicar** e pode fechar a janela. O dispositivo continua disponível e volta com o mesmo identificador quando o PipeWire inicia novamente. O KCM não precisa abrir no login.

## 1. O que entregar primeiro

| Ação | Resultado esperado |
|---|---|
| Criar uma saída virtual | Os aplicativos podem enviar áudio a ela. As portas de monitor permitem captar esse sinal. A saída sozinha não toca nos alto-falantes. |
| Criar um microfone virtual | Os aplicativos podem selecioná-lo para gravação. Ele fornece silêncio até receber sinal pelas portas de entrada. |
| Renomear | Muda o nome exibido. O identificador usado pelo mixer continua igual. |
| Desativar e reativar | O dispositivo sai do grafo e deixa de iniciar com a sessão. Reativar recupera a definição e a identidade. |
| Excluir | Remove a definição e o nó gerenciado. Na próxima inicialização ele continua ausente. |

Oferecer **mono** e **estéreo** para os nós virtuais na primeira versão. Essa escolha não limita os canais das placas físicas. Todos os dispositivos criados serão persistentes por padrão. O tipo é fixo após a criação. Alterar canais pode exigir recriar o nó e interromper conexões, por isso a interface deve avisar antes de aplicar.

### Garantias na criação e edição

- **Cardinalidade 0..N por dispositivo virtual.** Cada saída ou microfone virtual pode ter zero, uma ou várias placas físicas distintas. Com a lista vazia, o virtual funciona mesmo sem hardware e nenhum perfil é alterado. Uma placa pode participar de vários virtuais. O vínculo disponibiliza os canais para roteamento explícito, sem conectar sinais automaticamente.
- **Perfil travado em Pro Áudio (`pro-audio`).** Listar todos os perfis anunciados por cada placa vinculada e indicar a disponibilidade de cada um. Enquanto houver pelo menos um vínculo com um virtual habilitado, manter apenas Pro Áudio ativo nessa placa. Preservar os demais perfis para consulta e uso posterior.
- **Todos os canais físicos crus.** Expor individualmente cada entrada de captura e cada saída de reprodução de todos os nós físicos da placa, identificadas por placa, interface, direção e índice. Preservar a ordem e a identificação originais, sem mistura, remapeamento automático, efeitos ou redução a estéreo. Portas de monitor não contam como entradas físicas.

**Exemplo de uso.** Criar a saída “Gravação” e direcionar um player para ela. Um gravador compatível com o monitor dessa saída poderá captar o player. Para um programa que aceita apenas microfones, a ligação do monitor a um microfone virtual precisa ser explícita. Criar os dois dispositivos não os conecta. A primeira versão preserva as definições dos dispositivos. A automação dessas ligações vem na etapa de cabos virtuais.

## 2. Arquitetura nativa

Criar um KCM independente do **Controle de Som 3.1**, com a mesma base de desenvolvimento para Plasma 6. Usar C++20, CMake, ECM, Qt 6 Quick, Kirigami, KF6 KCMUtils e KI18n. Registrar o plugin com `kcmutils_add_qml_kcm`, subclasse de `KQuickConfigModule` e metadados próprios. Verificar a categoria de áudio nas Configurações do Sistema e a abertura direta por `kcmshell6 kcm_virtualizacao`.

| Componente proposto | Responsabilidade |
|---|---|
| `kcm/ui/main.qml` e editor | Lista, formulário, prévia das mudanças, mensagens e ações acessíveis por teclado. |
| `VirtualizacaoModule` e `DeviceModel` | Integrar Carregar, Aplicar e Reverter. Separar rascunho, definição salva e estado observado. |
| `DeviceStore` | Validar, ler e gravar o único arquivo gerenciado. Controlar versão, bloqueio e recuperação. |
| `PipeWireClient` | Usar `libpipewire-0.3` para enumerar perfis (`EnumProfile`), ler o perfil ativo (`Profile`), observar dispositivos, nós, portas e links, criar e remover objetos. Encaminhar eventos à thread do Qt sem bloquear a interface. |
| Extensão de política do WirePlumber | Ler os vínculos ao iniciar e a cada alteração do arquivo gerenciado. Manter Pro Áudio nas placas envolvidas mesmo com o KCM fechado. Revalidar o perfil e as portas ao iniciar a sessão, reconectar a placa ou detectar uma troca externa de perfil. |
| `DeviceReconciler` | Comparar o que foi salvo com o que existe, calcular as diferenças e conferir o resultado. |

O PipeWire mantém os nós. O WirePlumber continua responsável pela política da sessão. O KCM não instala outro serviço residente, não inicia scripts no login e não depende de comandos de shell, de módulos PulseAudio ou de privilégios administrativos para gerenciar os dispositivos do usuário.

## 3. Identidade e persistência

Usar a fábrica `adapter` com `factory.name = support.null-audio-sink` e `node.virtual = true`. Para a saída, usar `media.class = Audio/Sink`. Para o microfone, usar `Audio/Source/Virtual` com `monitor.passthrough = true`. Mapear mono para `[MONO]` e estéreo para `[FL, FR]`. Manter baixa a prioridade de sessão e deixar a taxa de amostragem a cargo do grafo.

- Cada dispositivo virtual recebe um UUID. O `node.name` é `kvirt.sink.<uuid>` ou `kvirt.source.<uuid>`. O nome digitado vai apenas em `node.description`.
- Gravar `kvirt.owner = kcm_virtualizacao` e `kvirt.uuid`. Para modificar um nó, conferir a definição conhecida, o nome técnico, a classe e as propriedades de identificação completas. Se houver colisão, exibir conflito e preservar o objeto.
- IDs numéricos do PipeWire valem somente na conexão atual. Após uma reconexão, descartar os IDs e reler o grafo antes de agir.

**Arquivo exclusivo do usuário**

```text
$XDG_CONFIG_HOME/pipewire/pipewire.conf.d/80-kcm-virtualizacao.conf
```

Quando `XDG_CONFIG_HOME` não estiver definido, usar `~/.config`. Verificar se a instância local usa esse diretório. Se a sessão usar outra configuração ou um servidor remoto, informar a divergência antes de gravar.

Gerar JSON estrito com `QJsonDocument`. A seção `context.objects` contém uma entrada por dispositivo habilitado com `flags = [nofail]`. A seção privada `kcm.virtualizacao` contém a versão do formato e as definições desativadas. Cada definição fica em uma única lista. O PipeWire lê os objetos ao iniciar. O KCM consegue reconstruir o cadastro desse mesmo arquivo, sem manter uma segunda lista no KConfig.

Na seção privada, guardar por UUID do virtual uma lista de identificadores físicos estáveis e sem duplicatas. Lista ausente ou vazia equivale a zero vínculos. Manter os vínculos ao desativar o virtual, mas contar apenas os habilitados para controlar a trava. Se a identidade de uma placa for ambígua, indicar **Conflito** e não alterar nenhuma das candidatas.

Antes da primeira trava, registrar o perfil anterior uma única vez por placa. Quando o último vínculo ativo terminar por desvinculação, exclusão ou desativação do virtual, liberar a trava e restaurar esse perfil se ainda estiver disponível. Se a placa estiver desconectada, conservar a restauração pendente até identificá-la novamente.

Usar `QLockFile` e `QSaveFile`, comparar o conteúdo com a versão lida e guardar a última revisão válida fora de `pipewire.conf.d`. Recusar arquivos desconhecidos, versões incompatíveis e alterações externas não conciliadas. Validar tipo, UUID, nome, canais e propriedades permitidas. Nunca aceitar trechos livres de configuração. A opção `nofail` ajuda se uma fábrica falhar, mas a sintaxe ainda precisa ser validada antes da gravação.

## 4. Como funciona o botão Aplicar

1. **Conferir.** Validar o rascunho e obter um retrato atual do grafo. Mostrar as placas afetadas e as trocas de perfil previstas. Avisar sobre possíveis interrupções de áudio. Pedir confirmação para remover ou recriar um nó em uso. Cancelar preserva tudo.
2. **Salvar.** Gravar a configuração validada de forma atômica. Se a escrita falhar, manter a sessão intacta e o rascunho disponível.
3. **Atualizar a sessão.** Criar objetos ausentes via `pw_core_create_object` com `object.linger = true` para que sobrevivam ao fechamento do KCM. Remover via `pw_registry_destroy` apenas nós cuja identidade foi reconfirmada. Usar a revisão anterior para reconhecer exclusões. Preservar objetos inalterados.
4. **Validar cada vínculo.** A política do WirePlumber deve selecionar `pro-audio` pelo nome e corrigir mudanças externas enquanto durar a trava. Após a troca, aguardar a recriação dos nós, reler o perfil ativo e comparar as portas de captura e reprodução com o mapa de canais informado pelo driver para cada interface. Não reduzir a contagem com `api.acp.pro-channels`. Só confirmar o vínculo com a trava vigente e todos os canais presentes.
5. **Confirmar.** Aguardar os eventos do registro e a sincronização com `pw_core_sync`. Conferir quantidade, estado e propriedades. Aplicar duas vezes deve produzir o mesmo grafo, sem duplicatas.
6. **Tratar falhas.** Se o servidor estiver indisponível, permitir salvar para a próxima inicialização com aviso explícito. Se a alteração em tempo real falhar, mostrar **Salvo, aplicação pendente**, o motivo e as ações **Tentar novamente** e **Restaurar versão anterior**. Reler o grafo antes de repetir. Não reiniciar o áudio automaticamente.

Se faltar a placa, a política de trava, o perfil Pro Áudio ou algum canal, marcar o vínculo afetado como **Pendente** e detalhar a causa. Preservar o virtual e os demais vínculos válidos. Não substituir a placa, aceitar outro perfil ou tratar um mapa incompleto como sucesso. Revalidar quando o recurso voltar.

O arquivo recupera os dispositivos após reiniciar o servidor. A propriedade `object.linger` cobre o intervalo entre fechar a janela e encerrar o servidor atual. Uma operação parcial deve continuar identificável ao reabrir o KCM, inclusive uma exclusão pendente. Conservar o registro das operações inconclusas até confirmar o resultado, sem usá-lo como cadastro de dispositivos.

## 5. Interface e convivência com o mixer

A página principal terá **Adicionar dispositivo**, busca e uma lista com nome, tipo, canais, ativação e estado. Distinguir **Disponível**, **Em uso**, **Desativado**, **Pendente** e **Conflito**. Um nó suspenso por falta de áudio continua disponível. O formulário informa de onde vem o sinal e para onde ele vai. **Reverter** descarta apenas mudanças ainda não aplicadas.

No formulário, oferecer seleção múltipla de **Dispositivos físicos**, inicialmente vazia. Para cada placa, mostrar os perfis, destacar **Pro Áudio travado** quando confirmado e listar separadamente as entradas e saídas físicas. Exibir os canais esperados e encontrados e identificar os ausentes.

O Controle de Som 3.1 identifica dispositivos pelo tipo e pelo nome técnico, oculta fontes terminadas em `.monitor` e pode devolver aplicativos à saída padrão. Por isso, testar o microfone como fonte independente e a saída com o roteamento automático do mixer ativo e pausado. Se houver disputa, explicar como identificá-la. O novo KCM não deve mover streams à força, mudar o padrão do sistema, escrever nas preferências do mixer ou alterar nós `som31.*`.

## 6. Ordem de implementação e critérios de aceite

| Etapa | Entrega | Como verificar |
|---|---|---|
| 1. Prova de integração | Cliente C++ mínimo em sessão isolada com PipeWire, WirePlumber e PipeWire Pulse. | Criar os dois tipos, desconectar o cliente, verificar os nós, reiniciar o servidor de teste e remover nós restaurados. Verificar acesso aos marcadores e permissões de remoção. |
| 2. Cadastro e persistência | Modelo, validação, arquivo versionado e cópia de recuperação. | Testar acentos, aspas, nomes repetidos, UUID duplicado, edição concorrente, disco sem escrita e arquivo incompatível. Conferir a mesclagem com `pw-config`. |
| 3. Aplicação em tempo real | Comparação do grafo, extensão de política do WirePlumber, eventos, recuperação e diagnóstico. | Executar os testes de vínculos abaixo. Reaplicar sem duplicar, renomear mantendo a identidade, desligar e religar, simular perda de conexão e garantir que um nó externo homônimo não seja excluído. |
| 4. KCM e instalação | Plugin carregável, formulário, estados e tradução. | Abrir pelo KDE e pelo `kcmshell6`. Confirmar que cancelar não grava, o estado pendente sobrevive ao fechamento e um erro não congela a interface. |
| 5. Validação de áudio | Testes de sinal e compatibilidade com clientes reais. | Injetar um sinal de teste na saída, ligar seu monitor à entrada virtual na bancada e verificar a gravação e os canais. Sem ligação, verificar silêncio. Conferir o painel de áudio do Plasma e o Controle de Som 3.1. |

**Testes obrigatórios dos vínculos físicos**

| Cenário | Critério de aceite |
|---|---|
| Zero, uma e várias placas | Criar uma saída e um microfone em cada cenário. Reaplicar e reiniciar a sessão. Conferir as listas sem duplicatas, um nó por virtual e nenhuma alteração nas placas não selecionadas. |
| Placa multicanal | Com um virtual mono e uma placa de 8 entradas e 8 saídas, conferir todos os perfis e as 16 portas físicas em Pro Áudio. Testar cada canal com sinal isolado e verificar a correspondência de índice e direção, sem mistura. |
| Placa compartilhada | Vincular dois virtuais à mesma placa. Desativar um e verificar que a trava continua. Excluir o outro e conferir a restauração do perfil original. Reativar o primeiro e verificar a nova trava. |
| KCM fechado | Tentar trocar o perfil externamente, desconectar e reconectar a placa e reiniciar a sessão. Em cada caso, verificar a retomada de Pro Áudio e de todos os canais sem abrir o KCM. |
| Falha parcial | Simular ausência de Pro Áudio, perda de uma porta e indisponibilidade da política. Conferir o diagnóstico por placa e a recuperação sem substituir o hardware nem interromper vínculos válidos. |

**Condição para liberar.** Em uma nova sessão com o KCM fechado, cada definição habilitada aparece exatamente uma vez. Nenhuma desativada ou excluída reaparece. Cada vínculo confirmado exige Pro Áudio travado e todos os canais físicos crus expostos. Preservar as placas sem vínculo, os arquivos de terceiros e a escolha explícita de dispositivo padrão. Se a política da sessão escolher um virtual quando faltar hardware, mostrar esse fato no diagnóstico.

**Próxima extensão.** Oferecer um cabo virtual que conecte explicitamente uma saída a um microfone. Avaliar `libpipewire-module-loopback` com `context.modules`, validar como aplicar mudanças com o KCM fechado e impedir realimentação. Deixar roteamento por aplicativo, efeitos e mixagem a cargo das ferramentas correspondentes.

## 7. Verificações feitas no planejamento

O ambiente consultado tem Plasma 6.6.6, Qt 6.10.2, KF6 KCMUtils 6.24, PipeWire 1.6.2 e WirePlumber 0.5.13. Para compilar o cliente C++ será preciso disponibilizar os cabeçalhos de desenvolvimento de `libpipewire-0.3`. O pacote `libpipewire-0.3-dev` não foi encontrado no ambiente.

Em diretório temporário, `pw-config` mesclou o arquivo de exemplo com os dois objetos originais da distribuição. Uma instância mínima do PipeWire, sem conexão com a sessão do usuário, criou os dois nós. Reinícios independentes confirmaram a sequência abaixo.

| Configuração de teste | Saídas virtuais | Microfones virtuais |
|---|---:|---:|
| Inicial e após nova inicialização | 1 | 1 |
| Microfone desativado | 1 | 0 |
| Definições removidas | 0 | 0 |
| Configuração restaurada | 1 | 1 |

O teste demonstrou a criação dos nós pela configuração. O acesso ao servidor de áudio da sessão estava restrito. A criação em tempo real, o tráfego de áudio, a integração com o WirePlumber e a exibição nos aplicativos ainda precisam dos testes previstos acima.

## 8. Execução no projeto independente

O código, os testes e o workspace estão na pasta `/mnt/DADOS/VSCode/Virtualizacao-de-Som`. O [guia do projeto](README.md) descreve a compilação e a instalação. Nenhum arquivo do Controle de Som 3.1 faz parte do projeto.

| Etapa | Resultado verificado | Validação restante |
|---|---|---|
| Cadastro | Configuração versionada, bloqueio, gravação atômica, vínculos 0..N, cópia anterior e registro de operações. Testes de concorrência e de arquivos inválidos passaram. | Exercitar uso prolongado com edições concorrentes na sessão do usuário. |
| PipeWire | O módulo usa a API C do WirePlumber 0.5 para criar e remover nós no PipeWire. O teste em cinco contextos isolados confirmou criação, reinício, desativação, exclusão e restauração dos nós pelo arquivo gerado. | O teste `sessao-completa` precisa de sockets Unix. A criação em tempo real, a integração com Pulse e o sinal de áudio ainda aguardam esse teste. |
| Política | A extensão Lua executou com os recursos de configuração e estado do WirePlumber e placas simuladas. O teste verificou compartilhamento, correção de troca externa, perfil anterior e identidade ambígua. | Testar placas reais, reconexão e mudanças de perfil com o KCM fechado. A política corrige trocas externas e pode ocorrer uma interrupção breve. |
| Interface | Plugin de produção compilado e aberto em modo gráfico fora da tela pelo `kcmshell6`. Teste de inclusão, cancelamento, aplicação sem servidor, leitura e restauração passou. A categoria do KDE é `input-devices`, a mesma do módulo de áudio local. | Conferir a exibição na sessão Plasma, o roteamento automático do mixer e a seleção do dispositivo padrão. |
| Canais | Teste de uma placa simulada com oito entradas, oito saídas e um virtual mono. A perda de uma porta deixa o vínculo pendente. | Comparar o mapa anunciado com a interface física e injetar sinal por canal para confirmar independência e ordem. |

A instalação de verificação usou uma pasta temporária. O teste não instalou a política na sessão de áudio do usuário. A liberação para uso em produção continua condicionada aos ensaios físicos e à validação de sessão completa.

## Referências técnicas

- [KDE — desenvolvimento de módulos das Configurações do Sistema](https://develop.kde.org/docs/features/configuration/kcm/)
- [PipeWire — configuração, arquivos complementares e criação de objetos](https://docs.pipewire.org/page_man_pipewire_conf_5.html)
- [PipeWire — propriedades dos objetos](https://docs.pipewire.org/page_man_pipewire-props_7.html), [API do núcleo](https://docs.pipewire.org/group__pw__core.html) e [registro de objetos](https://docs.pipewire.org/group__pw__registry.html)
- [WirePlumber — prioridades dos nós](https://pipewire.pages.freedesktop.org/wireplumber/daemon/configuration/priorities.html)
- [WirePlumber — configuração ALSA](https://pipewire.pages.freedesktop.org/wireplumber/daemon/configuration/alsa.html) e [seleção de perfis e rotas](https://pipewire.pages.freedesktop.org/wireplumber/scripting/existing_scripts/device.html)
- [PipeWire — módulo de loopback](https://docs.pipewire.org/page_module_loopback.html)
