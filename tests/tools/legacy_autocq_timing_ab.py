from pathlib import Path
import os
import subprocess,shlex,tempfile
os.chdir(Path(__file__).resolve().parents[2])
path='widgets/mainwindow.cpp'
def get_func(s):
 i=s.index('void MainWindow::on_autoCQButton_clicked(bool checked)');j=s.index('\nvoid MainWindow::on_msk144Button_clicked',i);return s[i:j]
a=get_func(subprocess.check_output(['git','show','HEAD:'+path],text=True));b=get_func(Path(path).read_text())
program=r'''
#include <QString>
#include <QElapsedTimer>
#include <QDebug>
#include <iostream>
#include <string>
#include <vector>
std::vector<std::string> events; bool kEnableAutoCqCallerQueue=true;
namespace SpecOp { enum {NONE,FOX}; }
struct Button { void setChecked(bool b){events.push_back(b?"set1":"set0");} };
struct Tabs {void setCurrentIndex(int n){events.push_back(n?"tab1":"tab0");}};
struct Browser{void erase(){events.push_back("erase");}};
struct UI{Button *txrb6=new Button,*cbAutoSeq=new Button,*autoButton=new Button; Tabs*tabWidget=new Tabs;Browser*houndQueueTextBrowser=new Browser;};
struct Queue{void clear(){events.push_back("clear");}};
struct MainWindow {UI*ui=new UI;bool m_autoCQ=false,m_ft2DeferredLogPending=false,m_logAfterOwn73=false,m_ft2QuickPeerSignaled=false,m_bCallingCQ=false,m_bAutoReply=false,m_auto=false;int m_nTx73=0,m_txRetryCount=0,m_lastNtx=0,m_cqRetryCount=0,m_ntx=1,m_QSOProgress=0,m_specOp=0;static const int CALLING=3;Queue m_callerQueue; void resetAutoCqBurstCadenceState(){events.push_back("reset");}void clearPendingAutoLogSnapshot(){events.push_back("snapshot");}void clearAutoCqPartnerLock(){events.push_back("partner");}void genStdMsgs(QString){events.push_back("messages");}void on_autoButton_clicked(bool){events.push_back("auto");m_auto=true;}void refreshCallerQueueDisplay(){events.push_back("refresh");}void check_button_color(){events.push_back("color");}void on_autoCQButton_clicked(bool);};
@FUNC@
int main(){for(bool checked:{false,true})for(bool autoOn:{false,true})for(int spec:{SpecOp::NONE,SpecOp::FOX})for(bool queue:{false,true}){events.clear();MainWindow w;w.m_auto=autoOn;w.m_specOp=spec;kEnableAutoCqCallerQueue=queue;w.on_autoCQButton_clicked(checked);for(auto const&e:events)std::cout<<e<<',';std::cout<<':'<<w.m_autoCQ<<w.m_auto<<w.m_ntx<<w.m_QSOProgress<<w.m_bCallingCQ<<'\n';}}
'''
flags=shlex.split(subprocess.check_output(['pkg-config','--cflags','--libs','Qt6Core'],text=True))
with tempfile.TemporaryDirectory() as d:
 results=[]
 for name,fn in [('before',a),('after',b)]:
  p=Path(d)/f'{name}.cpp';p.write_text(program.replace('@FUNC@',fn));exe=Path(d)/name;subprocess.run(['c++','-std=c++17','-O1',str(p),*flags,'-o',str(exe)],check=True);results.append(subprocess.check_output([str(exe)],text=True))
 assert results[0]==results[1]; print('PASS 16 before/after cases: AutoCQ enable/disable, auto TX state, FOX, caller queue; mocked Qt actions and final state')
