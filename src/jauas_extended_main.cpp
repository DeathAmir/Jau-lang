/*
    Jau assembler driver

    The object writer already promotes unresolved call targets to undefined
    symbols when a relocation actually references them. AOT historically emitted
    broad `.extern` declarations (for example printf/puts) even when no generated
    instruction called those functions. COFF consumers then saw unnecessary CRT
    dependencies in otherwise freestanding Jau library objects.

    This driver removes declarative `.extern` lines before invoking the existing
    assembler implementation. Real external references remain fully preserved:
    unresolved call relocations are detected by the assembler and promoted to
    undefined symbols exactly when they are used.
*/

#define main jauas_legacy_entry_point
#include "jauas_main.cpp"
#undef main

#include "jau/jau.hpp"

static int assemble_native_ir(int argc,char** argv){
    std::string input=argv[1],output,target;
    int opt=0;
    for(int i=2;i<argc;++i){
        std::string arg=argv[i];
        if(arg=="-o"&&i+1<argc)output=argv[++i];
        else if(arg=="--target"&&i+1<argc)target=argv[++i];
        else if(arg=="--object"||arg=="--format=object"){}
        else if(arg.size()==3&&arg.rfind("-O",0)==0&&arg[2]>='0'&&arg[2]<='3')opt=arg[2]-'0';
        else throw std::runtime_error("invalid JIR assembler option: "+arg);
    }
    if(output.empty()||target.empty())throw std::runtime_error("JIR requires -o and --target");
    std::string assembly;auto result=jau::lower_native_ir(input,target,opt,assembly);
    if(!result.ok)throw std::runtime_error(result.message);
    // Drop purely declarative externs just as the normal object path does.
    std::istringstream lines(assembly);std::ostringstream filtered;std::string line;
    while(std::getline(lines,line))if(!starts(trim(line),".extern "))filtered<<line<<'\n';
    std::istringstream stream(filtered.str());auto im=assemble_object_stream(stream,target);
    if(im.windows)return write_coff(im,output);
    return im.x64?write_elf64(im,output):write_elf32(im,output);
}

static bool jauas_object_mode(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--object") return true;
    }
    return false;
}

static std::string jauas_prune_declarative_externs(const fs::path& input) {
    std::ifstream source(input);
    if (!source) throw std::runtime_error("cannot open input: " + input.string());

    std::ostringstream filtered;
    std::string line;
    while (std::getline(source, line)) {
        const std::string cleaned = trim(line);
        if (starts(cleaned, ".extern ")) continue;
        filtered << line << '\n';
    }
    return filtered.str();
}

int main(int argc, char** argv) {
    try {
        if(argc>=2&&fs::path(argv[1]).extension()==".jir")return assemble_native_ir(argc,argv);
        if (argc < 2 || !jauas_object_mode(argc, argv)) {
            return jauas_legacy_entry_point(argc, argv);
        }

        const fs::path original = argv[1];
        const fs::path temporary = fs::temp_directory_path() /
            ("jauas_filtered_" + std::to_string(std::hash<std::string>{}(
                original.string() + std::to_string(static_cast<unsigned long long>(fs::file_size(original)))) ) + ".s");

        {
            std::ofstream output(temporary, std::ios::binary);
            if (!output) throw std::runtime_error("cannot create temporary filtered assembly");
            output << jauas_prune_declarative_externs(original);
        }

        std::vector<std::string> arguments;
        arguments.reserve(static_cast<std::size_t>(argc));
        for (int i = 0; i < argc; ++i) arguments.emplace_back(argv[i]);
        arguments[1] = temporary.string();

        std::vector<char*> raw;
        raw.reserve(arguments.size());
        for (auto& argument : arguments) raw.push_back(argument.data());

        const int result = jauas_legacy_entry_point(static_cast<int>(raw.size()), raw.data());
        std::error_code ec;
        fs::remove(temporary, ec);
        return result;
    } catch (const std::exception& exception) {
        std::cerr << "jauas: " << exception.what() << "\n";
        return 1;
    }
}
