# GNSS-LAB — Patch 001 / v0.1.0

Sempre pronto. Sempre incompleto.

Sistema local de auditoria e futuro processamento geodésico de levantamentos Ashtech ProMark 200 base/rover. C++26 (modo de compilação), Boost.Beast/JSON, libarchive, OpenSSL; HTML/CSS/JS sem CDN. Sem banco de dados por enquanto: cada execução tem manifesto próprio e originais por hash. Interface inspirada na família MORFO/RIZOMA, ainda não comparada ao CSS do MORFO local. Nome e porta 8791 provisórios.

## Fedora
Em ambiente de desenvolvimento com compilador que aceite `-std=c++26`:

```sh
sudo dnf install gcc-c++ cmake boost-devel libarchive-devel openssl-devel python3
./build.sh
./run.sh
```
No Silverblue, use um toolbox com acesso ao diretório do projeto, ou seu ambiente de desenvolvimento existente. Não é necessário instalar Python para executar o aplicativo; apenas para os testes. Se a porta estiver ocupada: `GNSS_PORT=8792 ./run.sh`. Abra exatamente `http://127.0.0.1:8791/` (ou porta escolhida). Ctrl+C encerra o servidor. Não expor externamente; servidor síncrono de usuário único, sem autenticação ou TLS, com limites de tamanho, não endurecido para produção em rede.

## CLI
```sh
./build/gnss-lab audit '/caminho/base(1).zip' var/lev 2026-11-26 base
./build/gnss-lab audit '/caminho/rover.zip' var/lev 2026-11-26 rover
python3 tests/smoke.py build/gnss-lab
python3 tests/smoke.py build/gnss-lab --real '/caminho/base(1).zip'
```
A interface permite as mesmas operações e reabre auditorias anteriores. Cada importação tem ID próprio; `var/lev/<id>/source.zip` preserva os bytes exatos do arquivo, `raw/<sha256>` preserva conteúdos individuais, `audit.json` guarda nomes originais, hashes, pontos e evidências, `points.csv` e `points.geojson` contêm somente pontos geográficos reconhecidos no WKT específico. Não há sobrescrita das auditorias. A data de campo é uma hipótese fornecida pelo operador, não confirmação temporal. A deduplicação por conteúdo mantém os nomes no inventário (diagnóstico técnico aplicado à primeira ocorrência). CSV especializado para exportação Ashtech com linhas simples, não parser universal. Evite abrir CSV não confiável em planilhas com fórmulas habilitadas. Altitude é elipsoidal, não ortométrica. ZIP com até 128 MiB, expansão até 512 MiB, até 5000 entradas. Não extrai usando caminhos fornecidos pelo ZIP.

## Validação realizada
Compilado com GCC 14.2 (`-std=c++26`) e CMake 3.31 em Linux Debian; Fedora ainda não testado. Modo C++26 não significa implementação integral da norma pelo compilador. Testes sintéticos: quadros válidos/inválidos, duplicatas, preservação SHA-256, travessia de diretório, ZIP inválido e rollback, bloqueio do PPK. Teste real: 24 arquivos, 22 conteúdos, 2 pontos, 1 candidato; arquivo principal com 6930 quadros CRC válidos, 3835 do grupo de observações e 648 efemérides com semana GPS módulo 1024 igual a 398. HTTP: GET interface, POST importação real, GET histórico, rejeição de Origin externo. Não foi realizado teste visual em navegador nem validação científica de posicionamento. O ZIP original do levantamento não é distribuído no pacote.

Leia `docs/GNSS-LAB-ARQ-001-v0.1.0.md` antes de desenvolver os próximos patches.

## Licença
Distribuído sob a licença **GNU General Public License v3.0 (GPL-3.0)**. Veja o arquivo [`LICENSE`](LICENSE) para mais detalhes.
