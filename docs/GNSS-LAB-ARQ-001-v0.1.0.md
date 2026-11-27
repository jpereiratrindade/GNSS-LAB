# GNSS-LAB-ARQ-001
Versão: 0.1.0 | Data: 2026-11-27 | Estado: experimental | Patch: 001

## Finalidade
Soluções profissionais e auditáveis dos pontos do rover, não apenas conversão de arquivos. Um resultado só poderá ser marcado como validado quando o processamento e os critérios de aceitação forem documentados e examinados. Não prometer precisão centimétrica sem evidência.

## Princípios
Originais imutáveis por convenção operacional, hashes e histórico por execução; preservar hipóteses e fatos separadamente; processamento reprodutível; interface nativa web leve. Não substituir coordenadas RAW por soluções calculadas. Não assumir que registros CSV identificam ocupações sem correspondência temporal. Usar o MORFO local como referência para harmonizar CSS e ícones sem modificar outros projetos.

## Evolução
- 001: auditoria e importação local, inventário SHA-256, observações contadas por grupo ATOM/CRC, evidências de data nominal/rollover e semana GPS; CSV/GeoJSON de coordenadas originais. C++ em um arquivo inicial para simplificar bootstrap; dividir módulos no próximo patch.
- 002: estudar a especificação ATOM, separar parser, decodificar épocas, constelações, código/fase L1/L2, Doppler, SNR, lock e atributos/identificadores. Testar com conversor independente do fabricante. Resolver ambiguidades temporais sem alterar arquivos brutos.
- 003: gerar RINEX OBS/NAV com metadados, escala temporal, tipos de observáveis, eventos, antena e validação independente (comparar épocas, satélites e valores).
- 004: associar base/rover, ocupações e intervalos simultâneos. Separar movimentos e pontos estáticos; conferir altura vertical/inclinada e ARP, antena/calibração. Impedir extrapolação sem dados.
- 005: determinar coordenadas de referência da base via marco conhecido, RBMC ou PPP, avaliar incertezas, referencial e época (SIRGAS2000 para produtos nacionais quando adequado). Documentar transformação e modelo de altitude quando ortométrica requerida.
- 006: integrar motor RTKLIB versionado, não reimplementar ambiguidades sem validação. Avaliar estático por ocupação ou cinemático/stop-and-go conforme dados; guardar configuração, logs, versão, efemérides, resultados fix/float, covariância e resíduos. Comparar processamento independente.
- 007: QA de soluções, continuidade, multipercurso, cycle slips, ambiguidades, geometria e cobertura, repetibilidade, controles independentes; limiares justificados pelo uso. Não declarar FIX sinônimo de precisão comprovada. Relatório por ponto e possibilidade de reprovação.
- 008: exportação profissional CSV, GeoJSON/GeoPackage, relatório, referencial/época e incertezas, controle de aprovação do operador; sem sobrescrever pontos originais.

## Bloqueios atuais
Não há decodificador integral, RINEX, associação base/rover, posição de referência confirmada, nem motor de solução. O primeiro candidato de 26/11/2026 é evidência convergente, não prova absoluta do intervalo de coleta. `ready_for_ppk` permanece false. É necessária a coleta do ZIP do rover e validação de referência/antena. Não usar o protótipo como certificação de levantamento.
