# Sincronização dos ports com o SDK xbased

Guia para uma integração futura. Nenhum port foi sincronizado. A referência técnica é a revisão funcional Linux `4b81a68` em `xber-cross`. Para comparar com a expansão anterior, usar a tag `xboxrecomp-expansion-validated-linux` em `c860a4a`. As duas tags são locais. Não assumir que um clone remoto já as contém.

## Preparação comum

1. Registar o commit do port, a revisão do seu SDK e os hashes de imagem, configuração e metadados. Separar alterações privadas e guardar saves, bindings e configurações. Usar uma branch de integração e uma pasta de dados descartável. Registar um arranque de controlo antes de integrar.
2. Inspecionar no Cross o delta efetivo com `git diff c860a4a 4b81a68 -- cross/runtime tests`. Se a base do port for anterior ou divergente, comparar também com o ancestral real. O SDK ativo é `cross/`. Os diretórios históricos de raiz e o projeto xbased não são fontes de substituição.
3. Seguir o [guia de criação](../docs/XBER-Cross.md) e a [referência XDK](../docs/XDK.md). Para um novo título, executar `tools/cross/prepare-title.py` com `--preflight`, scanner local e `--xdk` quando necessário. Num port existente fazer o inventário numa cópia isolada, comparar imports, endereços, layout e assinaturas ambíguas antes de aceitar alterações. Não sobrescrever configurações afinadas com a saída automática.
4. Preservar licenças e avisos. Manter XBE, disco, fontes geradas, símbolos privados, replays, saves e caches fora do SDK público.

## Ordem e dependências

| Conjunto | Revisões de referência | Verificação antes de prosseguir |
|---|---|---|
| Oráculos | cb31be2, bd08ede e asserções finais das [Fases 2](XBASED-PHASE-2.md) e [3](XBASED-PHASE-3.md) | Usar os testes finais. As primeiras sondas aceitavam divergências conhecidas |
| Superfícies | 8aba740, 6926d97, aaf7890, d528de0 | Manter juntos identidade, épocas e intervalos em texture, composição e barreiras em vulkan, Sync e tratamento de falha. Exigir zero divergências |
| Shaders e estados | cc0878d, 0494249, 96a1696, d26c9ea | Rever d3d8, shaders, texture e vulkan em conjunto. PixelKey, DrawConstants, cbuffer, seleção de formatos e hashes têm de concordar. Verificar os hooks privados |
| I/O | 9ddabbc | Preservar mutex por ficheiro, referências fortes ao evento e porto, Finish e ordem do bloco de estado |
| DirectSound | e83a3e4 | Preservar cache ADPCM, envelopes e execução de callbacks fora do mutex. Testar Release reentrante e bytes consumidos |
| XInput | 4a57427 | Requer gerações de handles e proteção da tabela já presentes na baseline. Testar fecho durante Poll e Connected |

O conjunto de I/O, o de áudio e o de input podem ser avaliados separadamente. A dependência entre shaders, constantes e pipeline impede transportar apenas a expressão de W ou o empacotamento isolado. Os testes da [Fase 4](XBASED-PHASE-4.md) documentam as sequências esperadas.

## 50 Cent · integração seletiva

- Inventariar primeiro o runtime próprio, hooks de vídeo e FMV, áudio, menus, controlos, definições e fluxo de saves. O adaptador privado de validação usa XDK 5849 e bindings próprios de gráficos e DirectSound. Não substituir o runtime do jogo pelo adaptador de teste.
- Portar por contrato e rever conflitos função a função. Começar pelos testes e pelos conjuntos independentes. Nos backends gráficos diferentes, aplicar apenas os contratos guest partilhados e manter recursos, apresentação e sincronização do backend do port. No percurso Vulkan rever compatibilidade dos hooks de sombras, saída, viewport e constantes. Preservar os pontos em que uma escrita CPU anuncia o intervalo efetivo.
- Recompilar e verificar depois de cada conjunto. Comparar arranque sem replay, logótipos, áudio e primeira transição de vídeo com o controlo. Para validação manual independente, verificar navegação por comando e teclado, menus e opções, pausa, regresso, vídeo, gameplay, decals, som, vibração, guardar e carregar numa cópia.
- O [diagnóstico 8.1](XBOXRECOMP-PHASE-8.1.md) identifica uma corrida guest no fecho de vídeo. Separar HDD vazio de perfil existente. Se ocorrer a falha, registar estado, thread e ponto de transição com os diagnósticos existentes. Não atribuir a causa ao renderer com base no último frame, nem mascarar com atrasos ou replay forçado. Os percursos curtos desta expansão não qualificam a campanha.

## Crimson Sea · atualização do SDK

- Atualizar a referência privada ao SDK ou a cópia vendorizada pelo mecanismo já usado no port. Preservar o adaptador, GameInfo, callbacks, patches de título, controlos, configurações e metadados XDK 5120. A árvore de ensaio deriva do arquivo privado 51993b7. Conferir diferenças face à árvore real antes de atualizar.
- Reconfigurar numa árvore nova com `XBER_TITLE_DIR` apontado ao título e `XBE_XDK_DIR` aos metadados privados. Reconstruir scanner, recompilador, host, mapeamento e partições. Comparar símbolos e overrides com o inventário anterior. Validar primeiro o executável estático.
- Verificar logótipos, Start/A, carregamento, personagem, texto do tutorial, movimento e diálogo. No teste manual, mudar a câmara e observar sombras, recorte, peças de duas faces, transparência e igualdade entre passes. Verificar pausa, áudio, retorno ao menu e persistência de dados. Repetir com as opções específicas do port ativas.

## Regeneração e aceitação

A ABI portátil permanece 2. O delta xbased não muda o gerador nem obriga por si só a migrar o formato do módulo. Reconstruir o host e os objetos que incluem headers alterados. Regenerar quando mudarem XBE, configuração, layout, hooks, toolchain, ABI ou fontes geradas. Para qualificar uma distribuição produzir um conjunto limpo e coerente de host, ferramentas, headers, configuração, bridge e módulo. Nunca transportar uma DLL ou ELF entre plataformas.

- Linux portátil usa `XBE_LINUX_PORTABLE_EXPERIMENT=ON`. Windows portátil usa `XBE_WINDOWS_PORTABLE=ON` e requer validação própria. Confirmar publicação inicial, carregamento sem preparação no segundo arranque e recuperação do módulo corrompido com o ensaio sintético, fora dos saves reais.
- As caches gráficas são locais ao dispositivo, driver e UUID. As entradas SPIR-V distinguem fonte, compilador e ABI de shader. Não distribuir caches privadas. Comparar frio e quente em diretórios isolados com a mesma resolução, escala e VSync.
- Executar a suite do SDK e os testes do port. Exigir `vulkan_surface_versions` sem divergências, profundidade, shaders, falha de submissão, I/O, áudio e input verdes. Separar capturas visuais e PCM das medições. Guardar logs de validação, versão do driver e passos manuais por plataforma.
- Se surgir regressão verificável, isolar o primeiro conjunto responsável comparando com o controlo. Repor a revisão anterior do SDK e o pacote correspondente numa árvore separada. Conservar dados do utilizador e evidência para diagnóstico. A aprovação Linux do SDK não substitui a aceitação de cada port.
