# GNSS-LAB — Ampliação do importador ZIP e recuperação de pontos

| Metadado | Valor |
|---|---|
| Documento | GNSS-LAB-DIR-003 |
| Versão | 0.1.0 |
| Data | 27/11/2026 |
| Natureza | Instrução de desenvolvimento e aceite |
| Incremento sugerido | Patch 002.1 |
| Antecedente | GNSS-LAB-DIR-002-v0.1.0.md |
| Ambiente | C++26, Toolbox `gnss-lab`, interface web local |
| Situação | Integrado no Patch 002.1 |

**Simples e leve. Sempre pronto. Sempre incompleto.**

## 1. Motivação e evidências

O rover ProMark 100 (serial 020011300405) permite visualizar 120 pontos do projeto `telado02`. O novo `rover(1).zip` resulta da cópia do CSV da memória interna para o cartão. O ZIP contém três arquivos regulares e uma entrada de diretório:

- `telado02.csv`: 20.461 bytes, 120 registros, na raiz do ZIP;
- `GNSS Raw Data/G0405A10.001`: 89 bytes, atributos, sem observações MES;
- `EncFiltLog.menc`: 1.232 bytes;
- `GNSS Raw Data/`: diretório.

## 2. Requisitos de ingestão

1. Percorrer todas as entradas regulares do ZIP, inclusive raiz e diretórios aninhados. Identificar CSV de trabalho por conteúdo (preâmbulo WKT e cabeçalho), não por nome `telado02` ou localização. Aceitar extensão sem distinção de maiúsculas/minúsculas.
2. Preservar ZIP, bytes do CSV e dos arquivos brutos, SHA-256, caminho original, número de linha e campos originais. Manter limites de tamanho, segurança de caminhos, detecção de duplicatas e rollback do importador.
3. Aceitar ZIP somente de pontos, somente de dados GNSS, ou misto; a ausência de MES é aviso, não motivo para rejeitar pontos. ZIP sem conteúdo reconhecido deve exibir diagnóstico explícito; não declarar levantamento GNSS válido.
4. Distinguir arquivos identificados, linhas lidas, registros completos/incompletos, registros geográficos interpretados e observações MES. Não usar o status RAW de um CSV como evidência de gravação de fase/código.
5. Mostrar arquivos de pontos numa seção própria da auditoria, inclusive CSV vazio, corrompido ou CRS não suportado. Preservar o motivo em `csv_issues`. Não eliminar arquivos de mesmo nome com hashes diferentes nem mesclar pontos pelo ID sozinho.

## 3. Parser CSV e CRS

Suporte obrigatório:

| Declaração observada | Coordenadas nativas | CRS horizontal |
|---|---|---|
| `COMPD_CS["WGS 84",GEOGCS[` com eixos Long/Lat | X longitude, Y latitude, Z altura elipsoidal | EPSG:4326 horizontal |
| `COMPD_CS["BRAZIL/SIRGAS 2000",GEOGCS[` com datum SIRGAS 2000, eixos X/East e Y/North, graus | X longitude, Y latitude, Z altura elipsoidal | EPSG:4674 horizontal |

Adotar `X/Y/Z` como coordenadas nativas quando o WKT identifica inequivocamente CRS geográfico e ordem de eixos; manter os campos `Latitude/Longitude/Altitude` separados em `original_fields`.

## 4. Testes de aceite com arquivos reais

| Arquivo | Arquivos regulares | Pontos geográficos | Candidatos brutos de 26/11/2026 |
|---|---:|---:|---:|
| `base(1).zip` | 24 | 2 | 1 |
| `rover.zip` | 19 | 13 | 0 |
| `rover(1).zip` | 3 | 120 | 0 |

Referência: Ashtech, *ProMark Field Software — Getting Started Guide*, seção "More About Job Files".
