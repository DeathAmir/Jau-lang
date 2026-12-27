    return as_double(a)*as_double(b);
}

static std::string read_text(const fs::path& p) { std::ifstream f(p, std::ios::binary); if(!f) throw Error("cannot open " + p.string()); std::ostringstream s; s<<f.rdbuf(); return s.str(); }
static void write_text(const fs::path& p, const std::string& s) { if(p.has_parent_path()) fs::create_directories(p.parent_path()); std::ofstream f(p, std::ios::binary); if(!f) throw Error("cannot write " + p.string()); f<<s; }

static std::string shell_quote(const std::string& x) {
#ifdef _WIN32
    std::string r="\""; for(char c:x){ if(c=='\"') r+="\\\""; else r+=c; } return r+"\"";
#else
    std::string r="'"; for(char c:x){ if(c=='\'') r+="'\\''"; else r+=c; } return r+"'";
#endif
}
static std::string trim_copy(std::string x){size_t a=0,b=x.size();while(a<b&&std::isspace((unsigned char)x[a]))++a;while(b>a&&std::isspace((unsigned char)x[b-1]))--b;return x.substr(a,b-a);}
static std::string lower_copy(std::string x){for(char&c:x)c=(char)std::tolower((unsigned char)c);return x;}
static std::string upper_copy(std::string x){for(char&c:x)c=(char)std::toupper((unsigned char)c);return x;}
static std::string replace_all(std::string s,const std::string&a,const std::string&b){if(a.empty())return s;size_t p=0;while((p=s.find(a,p))!=std::string::npos){s.replace(p,a.size(),b);p+=b.size();}return s;}
static uint64_t fnv1a64(const std::string&s){uint64_t h=1469598103934665603ull;for(unsigned char c:s){h^=c;h*=1099511628211ull;}return h;}

struct JsonValue {
    enum Kind { JNull, JBool, JNumber, JString, JArray, JObject } kind=JNull;
    bool boolean=false; double number=0; std::string text;
    std::vector<JsonValue> array;
    std::vector<std::pair<std::string,JsonValue>> object;
};
static std::string json_escape_impl(const std::string&s){std::string o;for(unsigned char c:s){switch(c){case '"':o+="\\\"";break;case '\\':o+="\\\\";break;case '\b':o+="\\b";break;case '\f':o+="\\f";break;case '\n':o+="\\n";break;case '\r':o+="\\r";break;case '\t':o+="\\t";break;default:if(c<0x20){const char*h="0123456789abcdef";o+="\\u00";o+=h[c>>4];o+=h[c&15];}else o+=(char)c;}}return o;}
static void json_utf8(std::string&o,uint32_t cp){if(cp<=0x7f)o+=(char)cp;else if(cp<=0x7ff){o+=(char)(0xc0|(cp>>6));o+=(char)(0x80|(cp&63));}else if(cp<=0xffff){o+=(char)(0xe0|(cp>>12));o+=(char)(0x80|((cp>>6)&63));o+=(char)(0x80|(cp&63));}else{o+=(char)(0xf0|(cp>>18));o+=(char)(0x80|((cp>>12)&63));o+=(char)(0x80|((cp>>6)&63));o+=(char)(0x80|(cp&63));}}
class JsonParser {
    const std::string&s;size_t p=0;
    void ws(){while(p<s.size()&&std::isspace((unsigned char)s[p]))++p;}
    [[noreturn]] void bad(const std::string&m)const{throw Error("JSON "+m+" at byte "+std::to_string(p));}
    uint32_t hex4(){if(p+4>s.size())bad("truncated unicode escape");uint32_t v=0;for(int i=0;i<4;++i){char c=s[p++];v<<=4;if(c>='0'&&c<='9')v+=c-'0';else if(c>='a'&&c<='f')v+=10+c-'a';else if(c>='A'&&c<='F')v+=10+c-'A';else bad("invalid unicode escape");}return v;}
    std::string string(){if(p>=s.size()||s[p++]!='"')bad("expected string");std::string o;while(p<s.size()){unsigned char c=(unsigned char)s[p++];if(c=='"')return o;if(c<0x20)bad("control character in string");if(c!='\\'){o+=(char)c;continue;}if(p>=s.size())bad("truncated escape");char e=s[p++];switch(e){case '"':o+='"';break;case '\\':o+='\\';break;case '/':o+='/';break;case 'b':o+='\b';break;case 'f':o+='\f';break;case 'n':o+='\n';break;case 'r':o+='\r';break;case 't':o+='\t';break;case 'u':{uint32_t cp=hex4();if(cp>=0xd800&&cp<=0xdbff){if(p+2>s.size()||s[p]!='\\'||s[p+1]!='u')bad("missing low surrogate");p+=2;uint32_t lo=hex4();if(lo<0xdc00||lo>0xdfff)bad("invalid low surrogate");cp=0x10000+((cp-0xd800)<<10)+(lo-0xdc00);}else if(cp>=0xdc00&&cp<=0xdfff)bad("unexpected low surrogate");json_utf8(o,cp);break;}default:bad("invalid escape");}}bad("unterminated string");}
    JsonValue value(){ws();if(p>=s.size())bad("expected value");if(s[p]=='"'){JsonValue v;v.kind=JsonValue::JString;v.text=string();return v;}if(s[p]=='{'){++p;JsonValue v;v.kind=JsonValue::JObject;ws();if(p<s.size()&&s[p]=='}'){++p;return v;}for(;;){ws();auto k=string();ws();if(p>=s.size()||s[p++]!=':')bad("expected :");v.object.push_back({k,value()});ws();if(p<s.size()&&s[p]=='}'){++p;return v;}if(p>=s.size()||s[p++]!=',')bad("expected , or }");}}
        if(s[p]=='['){++p;JsonValue v;v.kind=JsonValue::JArray;ws();if(p<s.size()&&s[p]==']'){++p;return v;}for(;;){v.array.push_back(value());ws();if(p<s.size()&&s[p]==']'){++p;return v;}if(p>=s.size()||s[p++]!=',')bad("expected , or ]");}}
        if(s.compare(p,4,"true")==0){p+=4;JsonValue v;v.kind=JsonValue::JBool;v.boolean=true;return v;}if(s.compare(p,5,"false")==0){p+=5;JsonValue v;v.kind=JsonValue::JBool;return v;}if(s.compare(p,4,"null")==0){p+=4;return JsonValue();}
        size_t a=p;if(s[p]=='-')++p;if(p>=s.size())bad("bad number");if(s[p]=='0')++p;else{if(!std::isdigit((unsigned char)s[p]))bad("bad number");while(p<s.size()&&std::isdigit((unsigned char)s[p]))++p;}if(p<s.size()&&s[p]=='.'){++p;if(p>=s.size()||!std::isdigit((unsigned char)s[p]))bad("bad fraction");while(p<s.size()&&std::isdigit((unsigned char)s[p]))++p;}if(p<s.size()&&(s[p]=='e'||s[p]=='E')){++p;if(p<s.size()&&(s[p]=='+'||s[p]=='-'))++p;if(p>=s.size()||!std::isdigit((unsigned char)s[p]))bad("bad exponent");while(p<s.size()&&std::isdigit((unsigned char)s[p]))++p;}JsonValue v;v.kind=JsonValue::JNumber;try{v.number=std::stod(s.substr(a,p-a));}catch(...){bad("bad number");}return v;}
public:explicit JsonParser(const std::string&x):s(x){}JsonValue parse(){auto v=value();ws();if(p!=s.size())bad("trailing data");return v;}
};
static std::string json_dump(const JsonValue&v){switch(v.kind){case JsonValue::JNull:return "null";case JsonValue::JBool:return v.boolean?"true":"false";case JsonValue::JNumber:{std::ostringstream o;o<<std::setprecision(15)<<v.number;return o.str();}case JsonValue::JString:return "\""+json_escape_impl(v.text)+"\"";case JsonValue::JArray:{std::string o="[";for(size_t i=0;i<v.array.size();++i){if(i)o+=",";o+=json_dump(v.array[i]);}return o+"]";}case JsonValue::JObject:{std::string o="{";for(size_t i=0;i<v.object.size();++i){if(i)o+=",";o+="\""+json_escape_impl(v.object[i].first)+"\":"+json_dump(v.object[i].second);}return o+"}";}}return "null";}
static const JsonValue* json_path(const JsonValue&root,const std::string&path){const JsonValue*cur=&root;size_t p=0;if(path.empty())return cur;while(p<path.size()){if(path[p]=='.'){++p;continue;}if(path[p]=='['){size_t e=path.find(']',p+1);if(e==std::string::npos)return nullptr;long long idx=-1;try{idx=std::stoll(path.substr(p+1,e-p-1));}catch(...){return nullptr;}if(cur->kind!=JsonValue::JArray||idx<0||(size_t)idx>=cur->array.size())return nullptr;cur=&cur->array[(size_t)idx];p=e+1;continue;}size_t e=p;while(e<path.size()&&path[e]!='.'&&path[e]!='[')++e;std::string key=path.substr(p,e-p);if(cur->kind!=JsonValue::JObject)return nullptr;const JsonValue*next=nullptr;for(auto&kv:cur->object)if(kv.first==key){next=&kv.second;break;}if(!next)return nullptr;cur=next;p=e;}return cur;}
static std::string json_scalar_or_dump(const JsonValue&v){if(v.kind==JsonValue::JString)return v.text;return json_dump(v);}
static std::string manifest_value(const std::string& text,const std::string& key){std::istringstream in(text);std::string line;while(std::getline(in,line)){line=trim_copy(line);if(line.empty()||line[0]=='#')continue;auto q=line.find('=');if(q==std::string::npos)continue;if(trim_copy(line.substr(0,q))==key){auto v=trim_copy(line.substr(q+1));if(v.size()>=2&&v.front()=='\"'&&v.back()=='\"')v=v.substr(1,v.size()-2);return v;}}return "";}
#ifndef _WIN32
static std::string decode_chunked(const std::string& body){std::string out;size_t p=0;while(p<body.size()){auto e=body.find("\r\n",p);if(e==std::string::npos)break;std::string hs=body.substr(p,e-p);size_t semi=hs.find(';');if(semi!=std::string::npos)hs=hs.substr(0,semi);size_t n=0;std::stringstream ss;ss<<std::hex<<hs;ss>>n;p=e+2;if(n==0)break;if(p+n>body.size())throw Error("truncated chunked HTTP body");out.append(body,p,n);p+=n;if(body.substr(p,2)=="\r\n")p+=2;}return out;}
static std::string http_get_plain_posix(const std::string& url,int redirects=0){
    if(redirects>5)throw Error("too many HTTP redirects");
    if(url.rfind("http://",0)!=0)throw Error("plain HTTP transport requires http:// URL");
    std::string u=url.substr(7),hostport,path="/";auto slash=u.find('/');if(slash!=std::string::npos){hostport=u.substr(0,slash);path=u.substr(slash);}else hostport=u;
    std::string host=hostport,port="80";auto colon=hostport.rfind(':');if(colon!=std::string::npos&&hostport.find(':')==colon){host=hostport.substr(0,colon);port=hostport.substr(colon+1);}
    addrinfo hints{},*res=nullptr;hints.ai_socktype=SOCK_STREAM;hints.ai_family=AF_UNSPEC;if(getaddrinfo(host.c_str(),port.c_str(),&hints,&res)!=0)throw Error("DNS lookup failed: "+host);
    int fd=-1;for(auto*r=res;r;r=r->ai_next){fd=::socket(r->ai_family,r->ai_socktype,r->ai_protocol);if(fd<0)continue;if(::connect(fd,r->ai_addr,r->ai_addrlen)==0)break;::close(fd);fd=-1;}freeaddrinfo(res);if(fd<0)throw Error("TCP connect failed: "+host+":"+port);
    std::string req="GET "+path+" HTTP/1.1\r\nHost: "+host+"\r\nUser-Agent: Jau/0.3\r\nAccept: */*\r\nConnection: close\r\n\r\n";size_t sent=0;while(sent<req.size()){ssize_t n=::send(fd,req.data()+sent,req.size()-sent,0);if(n<=0){::close(fd);throw Error("HTTP send failed");}sent+=(size_t)n;}
    std::string raw;std::array<char,8192>buf{};for(;;){ssize_t n=::recv(fd,buf.data(),buf.size(),0);if(n<0){::close(fd);throw Error("HTTP receive failed");}if(n==0)break;raw.append(buf.data(),(size_t)n);}::close(fd);
    auto split=raw.find("\r\n\r\n");if(split==std::string::npos)throw Error("malformed HTTP response");std::string head=raw.substr(0,split),body=raw.substr(split+4);auto line=head.find("\r\n");std::string status=head.substr(0,line);int code=0;{std::istringstream is(status);std::string proto;is>>proto>>code;}
    if(code>=300&&code<400){std::istringstream hs(head);std::string ln;while(std::getline(hs,ln)){if(!ln.empty()&&ln.back()=='\r')ln.pop_back();auto low=lower_copy(ln);if(low.rfind("location:",0)==0){auto loc=trim_copy(ln.substr(9));if(loc.rfind("http://",0)==0)return http_get_plain_posix(loc,redirects+1);throw Error("redirect requires HTTPS transport: "+loc);}}}
    if(code<200||code>=300)throw Error("HTTP status "+std::to_string(code));
    if(lower_copy(head).find("transfer-encoding: chunked")!=std::string::npos)body=decode_chunked(body);
    return body;
}
#endif
static std::string http_get_external(const std::string& url){
#ifndef _WIN32
    if(url.rfind("http://",0)==0)return http_get_plain_posix(url);
#endif
    fs::path tmp=fs::temp_directory_path()/("jau_http_"+std::to_string(fnv1a64(url))+".tmp");
#ifdef _WIN32
    std::string cmd="powershell -NoProfile -ExecutionPolicy Bypass -Command \"$ProgressPreference='SilentlyContinue';Invoke-WebRequest -UseBasicParsing -Uri '"+replace_all(url,"'","''")+"' -OutFile '"+replace_all(tmp.string(),"'","''")+"'\"";
#else
    std::string cmd="curl -LfsS --connect-timeout 15 --max-time 60 "+shell_quote(url)+" -o "+shell_quote(tmp.string());
#endif
    int rc=std::system(cmd.c_str()); if(rc!=0) throw Error("HTTP download failed for "+url+" (platform HTTPS transport unavailable or request failed)");
    auto out=read_text(tmp); std::error_code ec;fs::remove(tmp,ec);return out;
}


