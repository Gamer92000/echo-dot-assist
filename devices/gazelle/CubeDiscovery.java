import android.content.Context;
import android.net.nsd.*;
import android.os.*;
import android.util.Xml;
import org.xmlpull.v1.XmlPullParser;
import java.io.*;
import java.util.*;

/** Advertise the core's own service records through Android's existing mDNS daemon. */
final class CubeDiscovery {
    final NsdManager nsd;final Handler handler=new Handler(Looper.getMainLooper());
    static final class Registration {
        final String xml;
        final ArrayList<NsdManager.RegistrationListener> listeners=new ArrayList<>();
        boolean failed;
        Registration(String xml){this.xml=xml;}
    }
    final Map<String,Registration> registered=new HashMap<>();
    void remove(String name){
        Registration old=registered.remove(name);if(old==null)return;
        for(NsdManager.RegistrationListener l:old.listeners)try{nsd.unregisterService(l);}catch(RuntimeException ignored){}
    }
    CubeDiscovery(Context c){nsd=(NsdManager)c.getSystemService(Context.NSD_SERVICE);handler.post(this::tick);}
    void tick(){
        try{
            File[] files=new File(CubeAudio.HOME).listFiles((dir,name)->name.equals("services.xml")||name.matches("hassmic-plugin-[a-z0-9_-]+-[0-9]+\\.service"));
            if(files==null)return;
            Set<String> present=new HashSet<>();
            for(File file:files)present.add(file.getName());
            for(String name:new ArrayList<>(registered.keySet()))if(!present.contains(name))remove(name);
            for(File file:files){
                // EDA replaces complete files atomically. Compare contents: timestamps can miss quick withdrawals/updates.
                String xml=new String(java.nio.file.Files.readAllBytes(file.toPath()),java.nio.charset.StandardCharsets.UTF_8);
                Registration old=registered.get(file.getName());
                if(old!=null&&!old.failed&&old.xml.equals(xml))continue;
                ArrayList<NsdServiceInfo> records=new ArrayList<>();
                try(StringReader in=new StringReader(xml)){
                    XmlPullParser p=Xml.newPullParser();p.setInput(in);NsdServiceInfo record=null;String name="Cube Assist";
                    while(p.next()!=XmlPullParser.END_DOCUMENT){
                        if(p.getEventType()==XmlPullParser.START_TAG){String tag=p.getName();
                            if(tag.equals("name"))name=p.nextText();
                            else if(tag.equals("service")){record=new NsdServiceInfo();record.setServiceName(name);}
                            else if(record!=null&&tag.equals("type"))record.setServiceType(p.nextText());
                            else if(record!=null&&tag.equals("port"))record.setPort(Integer.parseInt(p.nextText()));
                            else if(record!=null&&tag.equals("txt-record")){String t=p.nextText();int k=t.indexOf('=');record.setAttribute(k<0?t:t.substring(0,k),k<0?"":t.substring(k+1));}
                        }else if(p.getEventType()==XmlPullParser.END_TAG&&p.getName().equals("service")&&record!=null){records.add(record);record=null;}
                    }
                }
                remove(file.getName());
                Registration registration=new Registration(xml);registered.put(file.getName(),registration);
                for(NsdServiceInfo record:records){
                    NsdManager.RegistrationListener listener=new NsdManager.RegistrationListener(){
                        public void onServiceRegistered(NsdServiceInfo info){CubeAudio.log("discovery: "+record.getServiceType()+" port="+record.getPort());}
                        public void onRegistrationFailed(NsdServiceInfo info,int code){CubeAudio.log("discovery registration failed: "+code);handler.post(()->registration.failed=true);}
                        public void onServiceUnregistered(NsdServiceInfo info){}
                        public void onUnregistrationFailed(NsdServiceInfo info,int code){CubeAudio.log("discovery unregister failed: "+code);}
                    };
                    try{nsd.registerService(record,NsdManager.PROTOCOL_DNS_SD,listener);registration.listeners.add(listener);}
                    catch(RuntimeException e){registration.failed=true;throw e;}
                }
            }
        }catch(Exception e){CubeAudio.log("discovery unavailable: "+e);}
        finally {if(CubeAudio.running)handler.postDelayed(this::tick,2000);}
    }
}
