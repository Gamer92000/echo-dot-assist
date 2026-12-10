/* Android-only integration probe. Compile with CubeDiscovery.java, NOT CubeAudio.java.
 * Its records live in a separate scratch directory and never touch Assist's own advertisements or audio. */
import android.content.Context;
import android.os.*;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

class CubeAudio {
    static final String HOME=System.getenv("CUBE_DISCOVERY_TEST_HOME");
    static boolean running=true;
    static void log(String s){System.out.println(s);}
}
public class CubeDiscoveryProbe {
    static CubeDiscovery discovery;
    static CubeDiscovery.Registration core,plugin;
    static final String PLUGIN="hassmic-plugin-audit-0.service";
    static Handler handler;
    static int phase;
    static void record(String file,String name,int port)throws Exception{
        String xml="<?xml version='1.0'?><service-group><name>"+name+"</name><service><type>_cubeaudit._tcp</type><port>"+port+"</port><txt-record>audit=yes</txt-record></service></service-group>";
        Files.write(new File(CubeAudio.HOME,file).toPath(),xml.getBytes(StandardCharsets.UTF_8));
    }
    static void check(boolean ok,String what){if(!ok)throw new AssertionError(what);System.out.println("PASS "+what);}
    static void step(){try{
        switch(phase++){
        case 0:
            core=discovery.registered.get("services.xml");
            check(core!=null&&!core.failed&&core.listeners.size()==1,"core registered");
            record(PLUGIN,"Cube discovery audit plugin",28994);break;
        case 1:
            plugin=discovery.registered.get(PLUGIN);
            check(plugin!=null&&!plugin.failed&&plugin.listeners.size()==1,"plugin registered");
            check(discovery.registered.get("services.xml")==core,"adding plugin preserves core");
            long stamp=new File(CubeAudio.HOME,PLUGIN).lastModified();
            record(PLUGIN,"Cube discovery audit plugin",28995);
            new File(CubeAudio.HOME,PLUGIN).setLastModified(stamp);break;
        case 2:
            check(discovery.registered.get(PLUGIN)!=plugin&&!discovery.registered.get(PLUGIN).failed,"same-timestamp update registered");
            check(discovery.registered.get("services.xml")==core,"updating plugin preserves core");
            check(new File(CubeAudio.HOME,PLUGIN).delete(),"withdrawal file removed");break;
        case 3:
            check(!discovery.registered.containsKey(PLUGIN),"plugin withdrawn");
            check(discovery.registered.get("services.xml")==core,"withdrawing plugin preserves core");
            new File(CubeAudio.HOME,"services.xml").delete();break;
        case 4:
            check(discovery.registered.isEmpty(),"all test records withdrawn");CubeAudio.running=false;System.exit(0);
        }
        handler.postDelayed(CubeDiscoveryProbe::step,3000);
    }catch(Throwable e){e.printStackTrace();CubeAudio.running=false;System.exit(1);}}
    public static void main(String[] args)throws Exception{
        if(CubeAudio.HOME==null||!CubeAudio.HOME.startsWith("/data/local/tmp/cube-parity-"))throw new IllegalArgumentException("isolated scratch path required");
        Looper.prepareMainLooper();
        handler=new Handler(Looper.getMainLooper());
        Class<?> at=Class.forName("android.app.ActivityThread");Object thread=at.getMethod("systemMain").invoke(null);
        Context context=(Context)at.getMethod("getSystemContext").invoke(thread);
        new File(CubeAudio.HOME).mkdirs();record("services.xml","Cube discovery audit core",28993);
        discovery=new CubeDiscovery(context);handler.postDelayed(CubeDiscoveryProbe::step,3000);Looper.loop();
    }
}
