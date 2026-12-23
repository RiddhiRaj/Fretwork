#include "window.h"
#include <QApplication>
#include <QJsonDocument>
#include <QJsonArray>
#include <QFileInfo>
#include <iostream>

int main(int argc,char** argv){
    using namespace fw;
    QCoreApplication::setOrganizationName("Fretwork");
    QCoreApplication::setApplicationName("Fretwork");
    try{
        const QString cmd=argc>1?QString::fromLocal8Bit(argv[1]):"";
        if(cmd=="--probe"&&argc==3){
            QCoreApplication app(argc,argv);
            const auto path=app.arguments()[2];
            auto result=path=="@lv2"?scanLV2():scanFile(path);
            QJsonArray rows;
            for(auto& d:result)rows.append(QJsonArray{d.format,d.path,d.id,d.name});
            std::cout<<"FRETWORK:"<<QJsonDocument(rows).toJson(QJsonDocument::Compact).constData()<<std::endl;
            return 0;
        }
        if((cmd=="--render"&&argc==4)||(cmd=="--render-demo"&&argc==3)){
            QCoreApplication app(argc,argv);
            QStringList warnings;
            auto p=cmd=="--render-demo"?demo():readProject(app.arguments()[2],false,warnings);
            if(!warnings.empty())fail("Offline CLI refuses external plug-ins. Use the desktop exporter for trusted projects.");
            QString file=app.arguments().last();
            if(QFileInfo::exists(file))fail("Output already exists");
            bounce(p,file,0,p.end());
            return 0;
        }
        if(cmd.startsWith("-")&&cmd!="--blank"){
            std::cerr<<"Usage: fretwork [--blank | session.fret]\n"
                     <<"       fretwork --render session.fret new.wav\n"
                     <<"       fretwork --render-demo new.flac\n";
            return cmd=="--help"?0:2;
        }
        QApplication app(argc,argv);
        fw::style();
        Window window(cmd.isEmpty(),cmd=="--blank"?QString():cmd);
        window.show();return app.exec();
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
