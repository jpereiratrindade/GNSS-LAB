# GNSS-LAB — Diretrizes de trabalho

**Consolidação do Patch 001 e desenvolvimento do Patch 002**

INFRAESTRUTURA CIENTÍFICA / GEODÉSIA DE CAMPO

| Metadado | Informação |
| --- | --- |
| Identificador | GNSS-LAB-DIR-002 |
| Versão / data | 0.1.0 / 27 de novembro de 2026 |
| Estado | Proposta de trabalho aprovada para execução |
| Antecedentes | GNSS-LAB-ARQ-001 v0.1.0; Patch 001; Hotfix 001.1 |
| Experimento | EXP-001: recuperação e decodificação da base, Telado, 26/11/2026 |
| Ambiente | Fedora Silverblue; Toolbox `gnss-lab`; C++26; interface web local |

## 1. Finalidade e princípios

O GNSS-LAB deve recuperar, processar, corrigir e validar geodeticamente os pontos levantados com o rover Ashtech ProMark 200 L1/L2, utilizando observações simultâneas da base. O resultado pretendido não é um simples conversor de formatos: é uma solução de posicionamento rastreável, reproduzível e qualificada para aplicações científicas de campo.

O sistema deve permanecer simples e leve, com núcleo em C++26, interface web em HTML, CSS e JavaScript sem dependências externas obrigatórias, iconografia SVG própria e identidade visual da família MORFO. A interface atual é uma aproximação; a harmonização deve utilizar os arquivos locais do MORFO como referência, sem alterar outros projetos. Manter o armazenamento por diretórios enquanto suficiente; não introduzir banco de dados ou serviços adicionais sem necessidade demonstrada.

**Sempre pronto. Sempre incompleto.** Cada patch deve deixar o sistema utilizável, preservar compatibilidade com dados existentes e tornar explícitos os limites de suas capacidades. Originais e derivados são entidades distintas; resultados incertos não podem ser promovidos automaticamente a soluções validadas.

## 2. Estado de partida e decisão de escopo

O Patch 001 e o Hotfix 001.1 foram executados no ambiente Fedora do laboratório. O servidor local e a interface foram confirmados, inclusive a importação do ZIP real. O Patch 002 deve concentrar-se na interpretação do formato ATOM, na reconstrução temporal e na auditoria das observações, sem antecipar a correção diferencial ou declarar precisão centimétrica.

**Entrega esperada:** código modular, resultados derivados consultáveis, visualizações científicas baseadas em dados reais, testes de regressão e relatório experimental. A conversão RINEX formal e o processamento diferencial permanecem etapas posteriores.

## 3. Linha de base experimental — levantamento de 26/11/2026

Fonte: `base(1).zip`, recuperado após acesso à pasta `GNSS Raw Data`. A auditoria exibida na interface do GNSS-LAB confirma 24 arquivos, 22 conteúdos distintos, dois pontos geográficos recuperados e um candidato bruto convergente. O ZIP contém também três entradas de diretório, não incluídas na contagem de arquivos.

| **Indicador** | **Resultado observado** |
| --- | --- |
| Arquivo principal | `G0338A07.102` (duas cópias idênticas) |
| Tamanho | 2.104.548 bytes |
| Quadros válidos / falhas | 6.930 / 0 falhas de CRC ou comprimento |
| Grupos ATOM | 3.835 observação (grupo 2/v1); 3.077 navegação (5/v1); 18 atributos (4/v1) |
| Efemérides GPS | 648 com semana modular 398; 18 PRNs distintos nas efemérides |
| Receptor / firmware | ProMark 200 / `s091Ht23`; série `020011270338` |
| Atributos encontrados | Antena `ASH111661`; identificadores `sala Labeco` e `Telado`; valores de offset vertical interpretados preliminarmente como 2,00 e 2,14 m |
| Evidência temporal | Data nominal 12/04/2007 + 1.024 semanas = 26/11/2026; semana GPS esperada 2446, módulo 1024 = 398 |

O arquivo `G0338A07.101` (28.410 bytes; 371 quadros válidos; 20 efemérides GPS com semana modular 398) deve servir como controle temporal: sua data nominal corrigida é 25/11/2026, um dia antes. A semana modular não distingue os dias nem os ciclos de 1.024 semanas por si só. Os horários de modificação ZIP também não demonstram início ou término de aquisição.

**Pontos recuperados do CSV** (coordenadas originais, não corrigidas):

| ID | Latitude | Longitude | h (m) | Registro |
| --- | --- | --- | --- | --- |
| base26102022 | -31.35032813 | -54.01691558 | 253,724 | Completo |
| L1/l2 | -31.34957877 | -54.01609038 | 243,607 | Incompleto |

O segundo ponto possui cinco dos 29 campos esperados; longitude, latitude e altura foram inferidas dos eixos do WKT. Não há associação temporal validada com o arquivo bruto. A coexistência de identificadores e offsets exige segmentar e confirmar as ocupações, inclusive se a base permaneceu estacionária no intervalo útil.

**Limite de interpretação:** 3.835 quadros de observação não equivalem necessariamente a 3.835 épocas. Os 18 PRNs de efemérides não representam o número de satélites rastreados simultaneamente. CRC válido confirma integridade estrutural, não qualidade geodésica.

## 4. Patch 002 — Decodificador ATOM e modelo de observações

**Objetivo:** converter quadros binários em registros científicos interpretáveis, com rastreabilidade de cada campo ao byte/bit de origem e à versão da especificação ATOM. Obter primeiro resultados verificáveis para o arquivo real da base; aceitar subtipos adicionais somente quando documentados e testados.

### 4.1. Organização do núcleo

- Separar do `src/main.cpp` o parser de transporte, o decodificador ATOM e as rotinas de auditoria: `src/gnss/atom/`, `src/gnss/time/` e `src/gnss/observations/`, sem misturar lógica HTTP com decodificação científica.
- Preservar a leitura RTCM-3, comprimento, CRC-24Q, identificação 4095, grupos, versões e subtipos; manter contagem de mensagens desconhecidas e falhas, sem interpretar campos não suportados.
- Elaborar matriz de campos com referência ao documento técnico ATOM (edição, seção, bit inicial, largura, sinal, escala, unidade, sentinelas e interpretação). Não atribuir significado, escala, unidade ou precisão a campos binários sem sustentação documental ou validação experimental independente.

### 4.2. Modelo de observações a recuperar

| **Dimensão** | **Campos previstos, quando disponíveis e documentados** |
| --- | --- |
| Tempo | Semana GPS modular e absoluta candidata; TOW; escala temporal; época; fonte da resolução do ciclo; UTC derivada com tabela de segundos intercalares versionada |
| Satélite / sinal | Constelação, PRN, sinal/código, frequência; canal GLONASS quando aplicável |
| Medidas | Pseudodistância (m); fase de portadora (ciclos); Doppler (Hz); C/N0 (dB-Hz) quando esta for a grandeza efetivamente codificada |
| Continuidade | Indicador de validade, tempo de lock, perda de lock, indícios de cycle slip e lacunas; distinguir ausência de observação de perda de continuidade |
| Atributos e eventos | Receptor, antena, offsets, identificadores de ocupação, eventos e suas referências temporais; não presumir que cada evento delimita um ponto |
| Proveniência | Hash da fonte, offset de quadro, grupo/subtipo/versão, versão do decodificador, estado de interpretação e motivo de ausência |

Não usar zero para representar medida ausente; utilizar nulo e estado explícito. Não inferir L1/L2 a partir do modelo do receptor. O suporte a fase, código e sinais deve ser demonstrado nos dados decodificados.

### 4.3. Reconstrução temporal e sessões

Resolver a semana absoluta por evidências independentes, ordenar as épocas e calcular duração, cadência observada, lacunas e segmentos contínuos somente após decodificação validada. Detectar mudanças de dia/semana, reinício e eventos. Manter a data de campo indicada pelo operador como hipótese, sem alterar o binário original.

## 5. Produtos derivados e interface web

Cada execução de decodificação deve ser vinculada ao ID de auditoria do Patch 001 e ao SHA-256 do arquivo selecionado, gerando diretórios derivados versionados em `var/lev/<id>/decoded/<execucao>/`, sem sobrescrever o `source.zip`, `raw/` ou `audit.json`.

| **Produto** | **Conteúdo** |
| --- | --- |
| `decode.json` | Manifesto, suporte a mensagens, métricas, evidências e diagnósticos |
| `epochs.csv` | Épocas únicas, contagem de satélites/sinais, segmentos, lacunas |
| `observations.csv` | Uma linha por época/satélite/sinal; medidas, unidades, validade e proveniência |
| `events.json` | Atributos, identificadores, mudanças de configuração e associação temporal, quando demonstrável |
| `navigation.jsonl` | Efemérides e parâmetros efetivamente decodificados; preservar subtipos e estados não suportados |

## 6. Critérios de aceite e limites

- Regressão integral dos testes do Patch 001 (ZIP real: 24 arquivos, 22 conteúdos, 2 pontos, 1 candidato convergente; `G0338A07.102`: 6.930 quadros e zero falhas).
- Testes unitários de truncamento, limites de leitura, campos inválidos, mensagens desconhecidas, continuidade temporal e determinismo.
- `ready_for_ppk` deve permanecer `false`.
- Sempre pronto. Sempre incompleto.
