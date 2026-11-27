#include <utility>
#include <boost/beast.hpp>
#include <boost/asio.hpp>
#include <boost/json/src.hpp>
#include <archive.h>
#include <archive_entry.h>
#include <openssl/evp.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <iomanip>
#include <map>
#include <regex>
#include <chrono>
#include <cmath>
#include <optional>
#include <semaphore>
#include <mutex>
#include <memory>
namespace fs=std::filesystem; namespace J=boost::json; namespace H=boost::beast::http; using tcp=boost::asio::ip::tcp; using namespace std::chrono;
constexpr size_t LIMIT=128*1024*1024;
std::string read(fs::path p){if(!fs::is_regular_file(p)||fs::file_size(p)>LIMIT)throw std::runtime_error("Arquivo inexistente ou grande demais");std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("Falha de leitura");return {std::istreambuf_iterator<char>(f),{}};}
void write(fs::path p,std::string_view s){std::ofstream f(p,std::ios::binary);f.write(s.data(),s.size());f.close();if(!f)throw std::runtime_error("Falha de escrita");}
std::string sha(std::string_view s){unsigned char b[EVP_MAX_MD_SIZE];unsigned n;if(!EVP_Digest(s.data(),s.size(),b,&n,EVP_sha256(),nullptr))throw std::runtime_error("SHA256");std::ostringstream o;for(unsigned i=0;i<n;i++)o<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(b[i]);return o.str();}
std::string safe(std::string s){boost::system::error_code ec;J::parse(J::serialize(J::value(s)),ec);if(ec)for(char& c:s)if((unsigned char)c>=128)c='?';return s;}
unsigned u(std::string_view b,size_t i){return (unsigned char)b[i];}
unsigned bits(std::string_view b,unsigned off,unsigned n){unsigned x=0;while(n--){x=x*2+((u(b,off/8)>>(7-off%8))&1);++off;}return x;}
unsigned crc(std::string_view b){unsigned c=0;for(unsigned char x:b){c^=unsigned(x)<<16;for(int k=0;k<8;k++)c=((c<<1)^((c&0x800000)?0x1864cfb:0))&0xffffff;}return c;}
struct Atom{int valid=0,bad=0,skipped=0,obs=0,nav=0,attr=0;std::map<unsigned,int> weeks;};
Atom atom(std::string_view b){Atom a;size_t p=0;while(p<b.size()){if(p+6>b.size()||u(b,p)!=0xd3||(u(b,p+1)&252)){++a.skipped;++p;continue;}size_t n=((u(b,p+1)&3)<<8)|u(b,p+2),end=p+n+6;if(end>b.size()||crc(b.substr(p,n+3))!=bits(b.substr(end-3,3),0,24)){++a.bad;++a.skipped;++p;continue;}auto x=b.substr(p+3,n);p=end;++a.valid;if(n<3||bits(x,0,12)!=4095)continue;auto g=bits(x,12,4),v=bits(x,16,3);if(g==2)++a.obs;if(g==4)++a.attr;if(g==5){++a.nav;if(v==1&&n==66&&bits(x,31,9)==1&&bits(x,40,12)==1019)++a.weeks[bits(x,58,10)];}}return a;}
std::string date_str(sys_days d){year_month_day y{d};std::ostringstream o;o<<int(y.year())<<'-'<<std::setw(2)<<std::setfill('0')<<unsigned(y.month())<<'-'<<std::setw(2)<<unsigned(y.day());return o.str();}
sys_days parse_date(std::string s){if(!std::regex_match(s,std::regex("[0-9]{4}-[0-9]{2}-[0-9]{2}")))throw std::runtime_error("Data: AAAA-MM-DD");year_month_day d{year{std::stoi(s.substr(0,4))},month{unsigned(std::stoi(s.substr(5,2)))},day{unsigned(std::stoi(s.substr(8,2)))}};if(!d.ok()||int(d.year())<1980)throw std::runtime_error("Data invalida");return sys_days(d);}
std::vector<std::string> csv(std::string_view l){std::vector<std::string> r;std::string t;bool q=false;for(size_t i=0;i<l.size();i++){char c=l[i];if(c=='"'){if(q&&i+1<l.size()&&l[i+1]=='"'){t+='"';++i;}else q=!q;}else if(c==','&&!q){r.push_back(t);t.clear();}else t+=c;}if(q)throw std::runtime_error("CSV com aspas incompletas");r.push_back(t);return r;}
std::string quote(std::string s){std::string o="\"";for(char c:s){if(c=='"')o+='"';o+=c;}return o+'"';}
std::optional<double> num(const std::string& s){try{size_t n;double d=std::stod(s,&n);if(n==s.size()&&std::isfinite(d))return d;}catch(...){}return {};}
void points(std::string_view b,const std::string& src,const std::string& hash,J::array& pts,J::array& issues){std::istringstream in{std::string(b)};std::string l,wkt;std::vector<std::string> h;int line=0;while(std::getline(in,l)){++line;if(!l.empty()&&l.back()=='\r')l.pop_back();if(l.starts_with("Id,Description,X,Y,Z,")){h=csv(l);break;}wkt+=l+'\n';}if(h.empty()){issues.push_back(J::value("Cabecalho CSV ausente"));return;}bool geo=wkt.find("COMPD_CS[\"WGS 84\",GEOGCS[")!=std::string::npos&&wkt.find("AXIS[\"Long\",East]")!=std::string::npos&&wkt.find("AXIS[\"Lat\",North]")!=std::string::npos&&wkt.find("VERT_DATUM[\"Ellipsoid\"")!=std::string::npos;
while(std::getline(in,l)){++line;if(!l.empty()&&l.back()=='\r')l.pop_back();if(l.empty())continue;try{auto r=csv(l);std::map<std::string,std::string> d;J::object original;for(size_t i=0;i<std::min(h.size(),r.size());i++){d[h[i]]=r[i];original[safe(h[i])]=safe(r[i]);}J::object p{{"source",src},{"sha256",hash},{"line",line},{"id",safe(d["Id"])},{"description",safe(d["Description"])},{"record_status",r.size()==h.size()?"completo":"incompleto"},{"status_original",safe(d["Status"])},{"quality","nao_pos_processado"},{"wkt",safe(wkt)},{"original_fields",original}};bool ex=!d["Latitude"].empty()&&!d["Longitude"].empty()&&!d["Altitude"].empty();auto lon=num(d[ex?"Longitude":"X"]),lat=num(d[ex?"Latitude":"Y"]),alt=num(d[ex?"Altitude":"Z"]);if(geo&&lon&&lat&&alt&&std::abs(*lon)<=180&&std::abs(*lat)<=90){p["longitude"]=*lon;p["latitude"]=*lat;p["altitude_elipsoidal_m"]=*alt;p["coordinate_source"]=ex?"Latitude/Longitude/Altitude":"X/Y/Z inferidos pelos eixos WKT";}else issues.push_back(J::value("Linha "+std::to_string(line)+": CRS/coordenadas nao confirmados"));pts.push_back(p);}catch(const std::exception& e){issues.push_back(J::value("Linha "+std::to_string(line)+": "+e.what()));}}}
struct ArchiveGuard{archive* a=archive_read_new();~ArchiveGuard(){archive_read_free(a);}};
std::string audit(std::string_view data,fs::path root,std::string date,std::string role){if(role!="base"&&role!="rover")throw std::runtime_error("Papel invalido");auto target=parse_date(date);int week=((target-sys_days{year{1980}/1/6}).count()/7)%1024;fs::create_directories(root);auto id=std::to_string(duration_cast<microseconds>(system_clock::now().time_since_epoch()).count());auto out=root/(".pending-"+id);if(!fs::create_directory(out))throw std::runtime_error("Colisao de auditoria");try{fs::create_directory(out/"raw");write(out/"source.zip",data);ArchiveGuard g;archive_read_support_format_zip(g.a);if(archive_read_open_memory(g.a,data.data(),data.size())!=ARCHIVE_OK)throw std::runtime_error("ZIP invalido");J::array files,pts,candidates;std::map<std::string,std::string> seen;size_t total=0,count=0;archive_entry* e=nullptr;int rc;
while((rc=archive_read_next_header(g.a,&e))==ARCHIVE_OK){if(++count>5000)throw std::runtime_error("Limite de entradas ZIP");if(archive_entry_filetype(e)==AE_IFDIR){archive_read_data_skip(g.a);continue;}if(archive_entry_filetype(e)!=AE_IFREG)throw std::runtime_error("Entrada nao regular no ZIP");std::string path=safe(archive_entry_pathname(e));std::string name=fs::path(path).filename();std::string b;char buf[65536];la_ssize_t n;while((n=archive_read_data(g.a,buf,sizeof buf))>0){total+=n;if(total>512*1024*1024||b.size()+n>LIMIT)throw std::runtime_error("Limite descompactado excedido");b.append(buf,n);}if(n<0)throw std::runtime_error("Falha de leitura/CRC ZIP");auto h=sha(b);J::object f{{"source",path},{"bytes",b.size()},{"sha256",h}};if(seen.contains(h)){f["duplicate_of"]=seen[h];files.push_back(f);continue;}seen[h]=path;std::string stored="raw/"+h;write(out/stored,b);f["stored_as"]=stored;
if(std::regex_match(name,std::regex("G[0-9A-Z]{5}[0-9]{2}\\.[0-9]{3}",std::regex::icase))){auto a=atom(b);J::object ws;for(auto [w,nw]:a.weeks)ws[std::to_string(w)]=nw;f["atom"]=J::object{{"frames_valid",a.valid},{"crc_or_length_failures",a.bad},{"unparsed_bytes",a.skipped},{"observations",a.obs},{"navigation",a.nav},{"attributes",a.attr},{"gps_week_mod1024",ws}};std::string nd="",corrected="",mt="",mtcorrected="";int y=2000+std::stoi(name.substr(6,2)),doy=std::stoi(name.substr(9,3));auto d=sys_days{year{y}/1/1}+days{doy-1};if(doy>0&&int(year_month_day{d}.year())==y){nd=date_str(d);corrected=date_str(d+weeks{1024});}if(archive_entry_mtime_is_set(e)){auto t=archive_entry_mtime(e);std::tm tm{};if(localtime_r(&t,&tm)){auto md=sys_days{year{tm.tm_year+1900}/month{unsigned(tm.tm_mon+1)}/day{unsigned(tm.tm_mday)}};mt=date_str(md);mtcorrected=date_str(md+weeks{1024});}}bool dateok=date==nd||date==corrected||date==mt||date==mtcorrected;bool weekok=a.weeks.size()==1&&a.weeks.contains(week);bool candidate=dateok&&weekok&&a.obs>0&&!a.bad&&!a.skipped;f["date_evidence"]=J::object{{"filename_date",nd},{"filename_plus_1024_weeks",corrected},{"archive_date_local",mt},{"archive_plus_1024_weeks",mtcorrected},{"expected_gps_week_mod1024",week},{"status",candidate?"candidato_convergente":weekok?"semana_compativel":"nao_confirmado"}};if(candidate)candidates.push_back(J::object{{"source",path},{"stored_as",stored},{"sha256",h}});
}else if(fs::path(name).extension()==".csv"||fs::path(name).extension()==".CSV"){J::array issues;auto before=pts.size();points(b,path,h,pts,issues);f["point_count"]=pts.size()-before;f["csv_issues"]=issues;}files.push_back(f);}
if(rc!=ARCHIVE_EOF){throw std::runtime_error("ZIP incompleto ou invalido");}
J::array features;std::ostringstream co;co<<"id,description,longitude,latitude,altitude_elipsoidal_m,record_status,quality,source,sha256,line\n"<<std::setprecision(15);for(auto& pv:pts){auto p=pv.as_object();if(!p.contains("longitude"))continue;J::array coords{p.at("longitude"),p.at("latitude"),p.at("altitude_elipsoidal_m")};auto props=p;props.erase("longitude");props.erase("latitude");features.push_back(J::object{{"type","Feature"},{"geometry",J::object{{"type","Point"},{"coordinates",coords}}},{"properties",props}});auto q=[&](const char* k){return quote(std::string(p.at(k).as_string()));};co<<q("id")<<','<<q("description")<<','<<p.at("longitude").as_double()<<','<<p.at("latitude").as_double()<<','<<p.at("altitude_elipsoidal_m").as_double()<<','<<q("record_status")<<','<<q("quality")<<','<<q("source")<<','<<q("sha256")<<','<<p.at("line").as_int64()<<'\n';}write(out/"points.csv",co.str());write(out/"points.geojson",J::serialize(J::object{{"type","FeatureCollection"},{"features",features}}));J::object report{{"version","0.1.0"},{"id",id},{"role",role},{"target_date",date},{"source_sha256",sha(data)},{"file_count",files.size()},{"unique_count",seen.size()},{"point_count",pts.size()},{"geographic_point_count",features.size()},{"files",files},{"points",pts},{"candidate_raw_files",candidates},{"ready_for_ppk",false},{"limitations",J::array{"Semana GPS modulo 1024 e datas nominais nao comprovam dia ou epocas.","ATOM: quadros contados; L1/L2 e intervalos ainda nao decodificados.","CSV: coordenadas originais, nao corrigidas; vinculacao temporal nao confirmada.","Datas ZIP locais/sem fuso garantido; rollover tratado como hipotese.","PPK bloqueado: RINEX validado, sobreposicao, coordenadas/antena da base e modo de processamento."}}};write(out/"audit.json",J::serialize(report));fs::rename(out,root/id);return id;}catch(...){fs::remove_all(out);throw;}}
// Bounded workers; each connection has its own I/O context and deadline.
void serve(fs::path root,fs::path web,unsigned short port){
    for(const char* name : {"index.html","style.css","app.js"}) if(!fs::is_regular_file(web/name)) throw std::runtime_error(std::string("Interface ausente: ")+(web/name).string());
    fs::create_directories(root);
    boost::asio::io_context listener;
    tcp::acceptor ac(listener,{boost::asio::ip::make_address("127.0.0.1"),port});
    std::string host="127.0.0.1:"+std::to_string(port);
    std::counting_semaphore<8> slots(8);
    std::mutex import_mutex;
    boost::asio::thread_pool pool(8);
    std::cout<<"GNSS-LAB http://"<<host<<"/ (8 HTTP workers)\n"<<std::flush;
    for(;;){
        slots.acquire();
        try {
            auto ctx=std::make_shared<boost::asio::io_context>();
            tcp::socket sock(*ctx);
            ac.accept(sock);
            boost::asio::post(pool,[ctx,sock=std::move(sock),&slots,&import_mutex,root,web,host]() mutable {
                struct Release { std::counting_semaphore<8>& s; ~Release(){s.release();} } release{slots};
                try {
                    boost::beast::tcp_stream s(std::move(sock));
                    boost::beast::flat_buffer buf;
                    H::request_parser<H::string_body> parser;
                    parser.body_limit(LIMIT);
                    boost::system::error_code ec;
                    s.expires_after(std::chrono::seconds(5));
                    H::async_read_header(s,buf,parser,[&](boost::system::error_code e,std::size_t){ec=e;});
                    ctx->run();
                    if(ec) return;
                    if(!parser.is_done()) {
                        ctx->restart();
                        s.expires_after(std::chrono::seconds(60));
                        H::async_read(s,buf,parser,[&](boost::system::error_code e,std::size_t){ec=e;});
                        ctx->run();
                        if(ec) return;
                    }
                    auto req=parser.release();H::response<H::string_body> res{H::status::ok,req.version()};res.keep_alive(false);res.set(H::field::content_type,"application/json; charset=utf-8");res.set(H::field::cache_control,"no-store");res.set("X-Content-Type-Options","nosniff");res.set("Content-Security-Policy","default-src 'self'; object-src 'none'; frame-ancestors 'none'; base-uri 'none'");auto target=std::string(req.target());try{if(req[H::field::host]!=host)throw std::runtime_error("Host local obrigatorio");if(req.method()==H::verb::post){if(req[H::field::origin]!="http://"+host||target!="/api/import"||req[H::field::content_type]!="application/zip")throw std::runtime_error("Importacao local invalida");std::lock_guard lock(import_mutex);auto id=audit(req.body(),root,std::string(req["X-Survey-Date"]),std::string(req["X-Survey-Role"]));res.body()=read(root/id/"audit.json");}else if(req.method()==H::verb::get){if(target=="/"||target=="/app.js"||target=="/style.css"){auto name=target=="/"?"index.html":target.substr(1);res.set(H::field::content_type,target=="/"?"text/html; charset=utf-8":target=="/app.js"?"application/javascript; charset=utf-8":"text/css; charset=utf-8");res.body()=read(web/name);}else if(target=="/api/runs"){J::array list;fs::create_directories(root);std::vector<std::string> ids;for(auto& p:fs::directory_iterator(root))if(p.is_directory()&&std::regex_match(p.path().filename().string(),std::regex("[0-9]+"))&&fs::is_regular_file(p.path()/"audit.json"))ids.push_back(p.path().filename().string());std::sort(ids.rbegin(),ids.rend());for(auto& id:ids){auto a=J::parse(read(root/id/"audit.json")).as_object();list.push_back(J::object{{"id",id},{"role",a.at("role")},{"target_date",a.at("target_date")},{"file_count",a.at("file_count")}});}res.body()=J::serialize(list);}else{std::smatch m;if(std::regex_match(target,m,std::regex("/api/runs/([0-9]+)/(audit.json|points.csv|points.geojson)"))){auto name=m[2].str();res.body()=read(root/m[1].str()/name);if(name=="points.csv")res.set(H::field::content_type,"text/csv; charset=utf-8");if(name!="audit.json")res.set(H::field::content_disposition,"attachment; filename="+name);}else{res.result(H::status::not_found);res.body()="{\"error\":\"Rota inexistente\"}";}}}else{res.result(H::status::method_not_allowed);res.body()="{}";}}catch(const std::exception& e){res.result(H::status::bad_request);res.set(H::field::content_type,"application/json; charset=utf-8");res.body()=J::serialize(J::object{{"error",safe(e.what())}});}
                    res.prepare_payload();
                    ctx->restart();
                    s.expires_after(std::chrono::seconds(30));
                    H::async_write(s,res,[&](boost::system::error_code e,std::size_t){ec=e;});
                    ctx->run();
                    s.socket().shutdown(tcp::socket::shutdown_both,ec);
                } catch(const std::exception& e){std::cerr<<"HTTP: "<<e.what()<<'\n';}
            });
        } catch(const std::exception& e){ slots.release(); std::cerr<<"Accept: "<<e.what()<<'\n'; }
    }
}
int main(int argc,char** argv){try{if(argc==6&&std::string(argv[1])=="audit"){auto id=audit(read(argv[2]),argv[3],argv[4],argv[5]);std::cout<<(fs::path(argv[3])/id/"audit.json").string()<<'\n';return 0;}if(argc==5&&std::string(argv[1])=="serve"){int p=std::stoi(argv[4]);if(p<1024||p>65535)throw std::runtime_error("Porta invalida");serve(argv[2],argv[3],static_cast<unsigned short>(p));return 0;}std::cerr<<"Uso: gnss-lab audit ARQUIVO.zip DIRETORIO AAAA-MM-DD base|rover\n     gnss-lab serve DIRETORIO WEB PORTA\n";return 2;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
