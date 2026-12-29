# XBER-Cross — Portable Compatibility Update

A baseline atual para sincronização dos ports é [`023a00c` (Vulkan shutdown)](VULKAN-SHUTDOWN-SYNCHRONIZATION-FIX.md). A correção mantém a ABI 4 e foi validada em Linux. A validação Windows da correção está pendente.

A fase de compatibilidade portátil ficou registada na tag local anotada **`portable-compatibility-validated`** na branch `xber-cross`. O código validado corresponde a `8a94ee3`. O commit de encerramento altera apenas documentação. Mantêm-se MIT, SDL3, Vulkan e ABI portátil 4.

## Resultados

| Fase | Ambiente | Resultado e âmbito |
| --- | --- | --- |
| [P1](PORTABLE-COMPATIBILITY-PHASE-1.md) | Linux | 43/43. PNG, ajustes multiplataforma e campos opcionais de GameInfo |
| [P2](PORTABLE-COMPATIBILITY-PHASE-2.md) | Linux | 44/44. Portable Instruction Hook Bridge tipado e ABI 4 |
| [P3.1](PORTABLE-COMPATIBILITY-PHASE-3.1.md) | CachyOS x86-64 | 44/44 em 14,99 s antes das correções Windows |
| [P3.2](PORTABLE-COMPATIBILITY-PHASE-3.2.md) | Windows x64 | 19/19 em 8,64 s após as correções, com link e execução nativos de guest.dll |
| Encerramento | CachyOS x86-64 | 2/2 em 1,47 s sobre `8a94ee3` |

Nos dois sistemas, os ensaios sintéticos cobriram static e portable com e sem instruction hooks, incluindo equivalência de registos, memória, desvios e reentrância. A migração de um cache real ABI 3 para ABI 4, a adição de um callback e a deslocação exclusiva do site provocaram regeneração automática. Os arranques seguintes reutilizaram os módulos. Os saves e as definições permaneceram iguais byte a byte.

## Verificação complementar no CachyOS

`553eb92` reforçou a validação de IHDR e do cabeçalho zlib antes da descodificação WIC e cobriu o alpha do splash. `03b2f69` corrigiu o teste de recuperação para corromper a DLL ativa após a regeneração. O cache de produção manteve-se inalterado.

Build temporário Release com Clang, Ninja, `BUILD_TESTING=ON` e `XBE_LINUX_PORTABLE_EXPERIMENT=ON`. Compilaram-se `xbe_symbols` e `png_decode`, preparou-se o título com `tests/synthetic_xbe.py --prepare` e configurou-se `XBER_TITLE_DIR` para compilar `Game_compiler` e as suas dependências.

```sh
ctest --test-dir "$build" -R '^(png_decode|execute_synthetic_title)$' --output-on-failure
```

- `png_decode` passou em 0,00 s no backend Linux com zlib.
- `execute_synthetic_title` passou em 1,47 s no modo portable ELF, incluindo arranque frio e quente, invalidação, corrupção e rejeição de módulo.

Não se observaram regressões nestes dois caminhos. A suite completa Linux não foi repetida no encerramento.

## Sincronização recomendada

1. Registar alterações locais e comparar cada SDK vendorizado com a tag. Preservar adaptadores, XDK e configurações privados. Atualizar em conjunto runtime, recompilador, ficheiros CMake e suporte da ABI 4.
2. Manter os includes TOML recursivos dentro de `config/`. O staging copia esta árvore para `compiler/config/`. Um include externo pode funcionar durante o desenvolvimento e faltar no pacote. Regenerar o manifesto e reconstruir host e pacote em conjunto. O hash do manifesto cobre nomes e tipos. A chave do cache também cobre os TOML, incluindo mudanças apenas de site.
3. No Headhunter: Redemption, comparar o manifesto com a referência de 239 sites e 87 callbacks (74 void, 13 bool, hash `0xab8665b706d4bbbc`). No Crimson Sea, confirmar o manifesto vazio, hash zero e os campos opcionais `preparation_header` e `preparation_title` de tipo `const char*`. Títulos sem hooks dispensam registo adicional.
4. Preservar `userdata/`. Com assets correspondentes e compilador funcional, verificar a publicação automática no primeiro arranque e o carregamento sem preparação no segundo. Comparar saves e definições e testar os fluxos reais de cada jogo em ambas as plataformas.

## Limites

Os ports foram consultados em leitura. Os ensaios usaram títulos sintéticos e drivers SDL dummy. Permanecem por verificar a execução comercial e a apresentação visual em hardware real. O backend WIC não valida integralmente todos os CRC de PNG. O HDR continua indisponível em Vulkan. As suites diferem por plataforma, com 25 testes exclusivos de Linux e comparação Windows com hooks realizada fora do CTest.
