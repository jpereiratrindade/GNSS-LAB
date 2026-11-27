# GNSS-LAB — Ampliação do ambiente de visualização e análise geoespacial

**Documento:** GNSS-LAB-DIR-004  
**Versão:** 0.1.0  
**Data:** 27/11/2026  
**Baseline:** Patch 002.1 — v0.2.1  
**Natureza:** Diretriz de desenvolvimento

## 1. Contextualização

A recuperação dos 120 pontos do levantamento Telado02 demonstra que, mesmo na ausência de observações brutas suficientes para a correção diferencial, existe um conjunto de informações geoespaciais relevante e plenamente utilizável, respeitadas suas limitações de precisão.

O GNSS-LAB não deve restringir sua utilidade ao processamento diferencial. Deve também constituir um ambiente de exploração, interpretação, avaliação e organização dos levantamentos GNSS.

## 2. Prioridades de implementação

- **Patch 002.2 — Interação cartográfica**: expansão da visualização, zoom centrado no cursor, pan, escala gráfica em metros (em CRS projetado via PROJ), orientação norte, coordenadas do cursor, seleção individual/múltipla (retângulo/polígono), pesquisa por ID, sincronização bidirecional mapa-tabela-atributos, controle de rótulos/marcadores, representação temática ampliada e exportação (total ou selecionados, incluindo CSV projetado e PNG).
- **Patch 002.3 — Análise espacial e qualidade**: medição de distâncias/áreas/perímetros, trajetória, perfis altimétricos e painel de qualidade.
- **Patch 002.4 — Camadas e representação tridimensional**: camadas externas, ortofotos e visualização 3D.
- **Evolução posterior — Comparação geodésica**: comparação entre coordenadas originais, corrigidas e incertezas.

## 3. Princípios

Núcleo em C++26, PROJ para transformações e projeções métricas, interface web leve sem dependências externas, identidade visual MORFO, funcionamento 100% local sem internet, originais imutáveis e distinção explícita entre pontos recuperados, corrigidos e validados.

**Simples e leve. Sempre pronto. Sempre incompleto.**
