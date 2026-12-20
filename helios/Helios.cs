// SPDX-License-Identifier: GPL-3.0-or-later
using System;
using System.Drawing;
using System.Windows.Forms;
using System.IO;
using System.Linq;
using System.Diagnostics;
using System.Collections.Generic;
using System.Reflection;
using System.Threading;
using System.ServiceProcess;

sealed class Dashboard : Form {
    static readonly Color Ink=Color.FromArgb(3,8,18), PanelColor=Color.FromArgb(11,18,31),
        Field=Color.FromArgb(22,33,51), TextColor=Color.FromArgb(241,245,250),
        Gold=Color.FromArgb(255,190,62), Muted=Color.FromArgb(167,184,207);
    readonly ComboBox network, quality, app, devices;
    readonly Label state, hint, request, driver, note;
    readonly Button power, pair, deny, forget, setup;
    readonly TextBox pin;
    readonly NotifyIcon tray;
    readonly System.Windows.Forms.Timer timer = new System.Windows.Forms.Timer{Interval=600};
    readonly string dataHome;
    readonly bool useService;
    bool attaching;
    Process child;
    bool stopping, closing, waiting, statusPending;
    object queuedAction;
    string requestId;
    int timeouts;

    /// <summary>Compose the host controls and notification icon. Opening the panel never starts capture.</summary>
    internal Dashboard(string home) {
        dataHome=home;
        useService=ServiceLink.Installed(home);
        if(useService)Shown+=(s,e)=>{attaching=true;StartHost();};
        AutoScaleMode=AutoScaleMode.Dpi;
        AutoScaleDimensions=new SizeF(96,96);
        ClientSize=new Size(892,560);
        Text=Brand.Product;
        BackColor=PanelColor;
        ForeColor=TextColor;
        FormBorderStyle=FormBorderStyle.FixedSingle;
        MaximizeBox=false;
        StartPosition=FormStartPosition.CenterScreen;
        Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath);
        var rail=new Panel{Bounds=new Rectangle(0,0,310,560),BackColor=Ink};
        Controls.Add(rail);
        using(var stream=Assembly.GetExecutingAssembly().GetManifestResourceStream("Helios.png"))
        using(var logo=Image.FromStream(stream))
            rail.Controls.Add(new PictureBox{Image=new Bitmap(logo),SizeMode=PictureBoxSizeMode.Zoom,Bounds=new Rectangle(0,10,310,310)});
        Rule(rail,28,325,254);
        LabelAt(rail,"HOST STATUS",28,346,230,22,9,Gold,true);
        state=LabelAt(rail,"Offline",26,368,264,42,21,TextColor,true);
        hint=LabelAt(rail,"Start the host to accept a connection.",28,415,262,59,10,Muted,false);
        power=ActionAt(rail,"Start host",28,482,254,46,true);
        power.Click+=(s,e)=>{ if(child==null) StartHost(); else StopHost(); };
        LabelAt(this,"Stream setup",342,21,320,48,22,TextColor,true);
        LabelAt(this,"WINDOWS    /    "+Brand.Version,695,36,164,20,9,Muted,true).TextAlign=ContentAlignment.MiddleRight;
        LabelAt(this,"Connection",344,84,300,22,10,Muted,true);
        LabelAt(this,"Bitrate limit",690,84,154,22,10,Muted,true);
        network=Picker(344,111,330);
        quality=Picker(690,111,170);
        quality.Items.AddRange(new[]{"15 Mbps","25 Mbps","50 Mbps"});
        quality.SelectedIndex=Host.QualityIndex(dataHome);
        RefreshNetwork();
        network.DropDown+=(s,e)=>RefreshNetwork();
        LabelAt(this,"Launch in Moonlight",344,161,220,22,10,Muted,true);
        app=Picker(344,188,208);
        app.Items.AddRange(new[]{Brand.Publisher,"Desktop"});
        app.SelectedIndex=0;
        LabelAt(this,"Shares the entire display. Desktop includes all audio. Game sessions use game audio only.",570,183,297,51,9.5f,Muted,false);
        Rule(this,344,249,516);
        LabelAt(this,"Pair a device",342,267,360,36,16,TextColor,true);
        request=LabelAt(this,"Choose this PC in Moonlight to request a PIN.",344,306,518,27,10,Muted,false);
        pin=new TextBox{AccessibleName="Moonlight PIN",MaxLength=4,UseSystemPasswordChar=true,BorderStyle=BorderStyle.FixedSingle,
            BackColor=Field,ForeColor=TextColor,Font=Face(15,true),TextAlign=HorizontalAlignment.Center,Bounds=new Rectangle(344,343,204,34)};
        Controls.Add(pin);
        pin.TextChanged+=(s,e)=>UpdateButtons();
        pin.KeyDown+=(s,e)=>{ if(e.KeyCode==Keys.Enter && pair.Enabled){pair.PerformClick();e.SuppressKeyPress=true;} };
        pair=ActionAt(this,"Pair",561,341,143,38,true);
        deny=ActionAt(this,"Decline",716,341,144,38,false);
        pair.Click+=(s,e)=>{if(pair.Enabled){Send(new{action="pair",id=requestId,pin=pin.Text});pin.Clear();}};
        deny.Click+=(s,e)=>Send(new{action="deny",id=requestId});
        LabelAt(this,"Paired devices",344,397,246,24,10,Muted,true);
        devices=Picker(344,425,360);
        forget=ActionAt(this,"Forget",716,423,144,38,false);
        forget.Click+=(s,e)=>{
            var d=devices.SelectedItem as Device;
            if(d!=null && MessageBox.Show(this,"Remove "+d+" and end any active stream?",Brand.Product,
                MessageBoxButtons.YesNo,MessageBoxIcon.Question)==DialogResult.Yes) Send(new{action="forget",id=d.uuid});
        };
        note=LabelAt(this,"",344,463,518,25,9.25f,Gold,false);
        Rule(this,344,495,516);
        driver=LabelAt(this,"",344,506,356,44,9.5f,Muted,false);
        setup=ActionAt(this,"Driver folder",716,505,144,38,false);
        setup.Click+=(s,e)=>{
            string folder=Path.Combine(Host.Root,"controller");
            if(Directory.Exists(folder))Process.Start(new ProcessStartInfo(folder){UseShellExecute=true});
            else note.Text="Extract the full package to access the driver installer.";
        };
        tray=new NotifyIcon{Text=Brand.Product,Icon=Icon,Visible=true};
        tray.DoubleClick+=(s,e)=>Restore();
        var menu=new ContextMenuStrip();
        menu.Items.Add("Open "+Brand.Name,null,(s,e)=>Restore());
        menu.Items.Add(useService?"Close dashboard":"Quit and stop host",null,(s,e)=>Close());
        tray.ContextMenuStrip=menu;
        Resize+=(s,e)=>{if(WindowState==FormWindowState.Minimized) Hide();};
        FormClosing+=(s,e)=>{if(child!=null){closing=true;e.Cancel=true;StopHost();}};
        FormClosed+=(s,e)=>{timer.Dispose();tray.Dispose();};
        timer.Tick+=(s,e)=>{
            if(child==null)return;
            if(waiting || stopping) {
                if(++timeouts>55) {
                    note.Text="Host timed out. Check "+Brand.Binary+".log before retrying.";
                    try{if(!child.HasExited) child.Kill();} catch(InvalidOperationException) {}
                }
            } else Send(new{action="status"},true);
        };
        ResetPanel();
    }

    /// <summary>Update the display for the current controller driver installation.</summary>
    void CheckDriver() {
        bool found=false;
        try {
            foreach(var item in ServiceController.GetDevices()) using(item) {
                if(item.ServiceName.Equals("ViGEmBus",StringComparison.OrdinalIgnoreCase) && item.Status==ServiceControllerStatus.Running) found=true;
            }
        } catch(SystemException){}
        driver.Text=found ? "Virtual Xbox controller driver is running." :
            "Install ViGEmBus once to use a controller from your TV.";
        setup.Visible=!found;
    }

    /// <summary>Retain the IP selection only if it is still attached to this PC.</summary>
    void RefreshNetwork() {
        string previous=network.SelectedIndex<0 ? Host.Loopback : Address;
        network.Items.Clear();
        network.DisplayMember="Value";
        foreach(var option in Host.Interfaces())network.Items.Add(option);
        network.SelectedIndex=Math.Max(0,network.Items.Cast<KeyValuePair<string,string>>().ToList().FindIndex(p=>p.Key==previous));
    }
    string Address {get{return ((KeyValuePair<string,string>)network.SelectedItem).Key;}}

    /// <summary>Initialize the branded backend and drain both pipes asynchronously.</summary>
    internal void StartHost() {
        if(child!=null)return;
        string address=Address;
        if(address!=Host.Loopback && MessageBox.Show(this,"Paired devices on "+address+" can see the whole screen, hear "+(app.SelectedIndex==1?"system":"game")+" audio and use a controller. Only start on a trusted home network.",Brand.Product,
            MessageBoxButtons.OKCancel,MessageBoxIcon.Information)!=DialogResult.OK) return;
        note.Text="";
        CheckDriver();
        try {
            if(!useService)Host.Configure(dataHome,address,new[]{15000,25000,50000}[quality.SelectedIndex],app.SelectedIndex==1);
            var p=Host.Create(dataHome,app.SelectedIndex==1);
            p.OutputDataReceived+=(s,e)=>{
                if(e.Data==null || !e.Data.StartsWith("@helios ",StringComparison.Ordinal))return;
                BeginInvoke((Action)(()=>{if(child==p && !stopping) ReadReply(e.Data.Substring(8));}));
            };
            p.Exited+=(s,e)=>BeginInvoke((Action)(()=>{
                if(child!=p)return;
                bool expected=stopping;
                child=null;
                p.Dispose();
                ResetPanel();
                if(!expected){note.Text="Host exited. Review "+Brand.Binary+".log in the host data folder.";Restore();}
                if(closing)Close();
            }));
            child=p;
            if(!p.Start())throw new InvalidOperationException("Unable to start the host.");
            p.BeginOutputReadLine();
            p.BeginErrorReadLine();
            state.Text="Starting";
            hint.Text="Checking the display and video encoder…";
            power.Text="Stop host";
            network.Enabled=quality.Enabled=app.Enabled=false;
            timer.Start();
            if(useService && !attaching)
                Send(new{action="start",address=address,bitrate=new[]{15000,25000,50000}[quality.SelectedIndex],desktop=app.SelectedIndex==1});
            else Send(new{action="status"});
        } catch(Exception ex) {
            if(child!=null){
                try{if(!child.HasExited) child.Kill();}catch(InvalidOperationException){}
                child.Dispose();child=null;
            }
            ResetPanel();
            MessageBox.Show(this,ex.Message,Brand.Product,MessageBoxButtons.OK,MessageBoxIcon.Error);
        }
    }

    /// <summary>Serialize one operation at a time, keeping the PIN out of arguments and files.</summary>
    void Send(object command,bool polling=false) {
        if(child==null || stopping)return;
        if(waiting) {
            // An input can coincide with the short background status request.
            if(!polling && statusPending && queuedAction==null){
                queuedAction=command;
                UpdateButtons();
            }
            return;
        }
        waiting=true;
        statusPending=polling;
        timeouts=0;
        try {child.StandardInput.WriteLine(Host.Json.Serialize(command));child.StandardInput.Flush();}
        catch(IOException){StopHost();}
        if(!polling) UpdateButtons();
    }

    /// <summary>Only retain a PIN while the same pairing request remains pending.</summary>
    void ReadReply(string raw) {
        waiting=statusPending=false;
        Reply r;
        try{r=Host.Json.Deserialize<Reply>(raw);}catch(ArgumentException){StopHost();return;}
        if(r==null || (r.pending!=null && r.clients==null)){ StopHost(); return; }
        if(useService && (attaching || r.pending!=null || !string.IsNullOrEmpty(r.error))){
            attaching=false;
            if(!r.active){
                if(!string.IsNullOrEmpty(r.error))note.Text=r.error;
                Detach();return;
            }
            for(int i=0;i<network.Items.Count;i++)
                if(((KeyValuePair<string,string>)network.Items[i]).Key==r.address)network.SelectedIndex=i;
            quality.SelectedIndex=r.bitrate==50000?2:r.bitrate==15000?0:1;
            app.SelectedIndex=r.desktop?1:0;
        }
        if(r.pending==null){
            note.Text=r.ok ? "Request processed." : "Request failed or expired. Try again in Moonlight.";
            Send(new{action="status"});
            return;
        }
        state.Text=r.streaming ? "Streaming" : "Ready";
        tray.Text=Brand.Product+" · "+state.Text;
        hint.Text=Address==Host.Loopback ? "This PC only   /   127.0.0.1" : "Add this PC in Moonlight\n"+Address;
        var first=r.pending.FirstOrDefault();
        string next=first==null ? null : first.id;
        if(next!=requestId) {
            requestId=next;
            pin.Clear();
            if(next!=null) {
                note.Text="";
                if(!Visible)tray.ShowBalloonTip(3000,Brand.Product,"A device wants to pair.",ToolTipIcon.Info);
            }
        }
        request.Text=first==null ? "Waiting for a pairing request from Moonlight." : first.ToString();
        if(!devices.Items.OfType<Device>().Select(d=>d.uuid).SequenceEqual(r.clients.Select(d=>d.uuid))) {
            var previous=devices.SelectedItem as Device;
            devices.Items.Clear();
            foreach(var d in r.clients)devices.Items.Add(d);
            if(r.clients.Length>0)devices.SelectedIndex=Math.Max(0,Array.FindIndex(r.clients,d=>previous!=null && d.uuid==previous.uuid));
            else devices.Items.Add("No paired devices");
            if(devices.SelectedIndex<0)devices.SelectedIndex=0;
        } else if(r.clients.Length==0 && devices.Items[0].ToString()!="No paired devices") {
            devices.Items[0]="No paired devices";
        }
        if(queuedAction!=null){
            var action=queuedAction;
            queuedAction=null;
            Send(action);
        }
        UpdateButtons();
    }

    /// <summary>Prevent actions using stale device IDs or partial PINs.</summary>
    void UpdateButtons() {
        pin.Enabled=requestId!=null && !stopping;
        bool accept=!waiting || (statusPending && queuedAction==null);
        pair.Enabled=pin.Enabled && accept && pin.Text.Length==4 && pin.Text.All(c=>c>='0' && c<='9');
        deny.Enabled=pin.Enabled && accept;
        devices.Enabled=devices.SelectedItem is Device && !stopping;
        forget.Enabled=devices.Enabled && accept;
    }

    /// <summary>Closing the write end also stops the child if it cannot consume a final command.</summary>
    internal void StopHost() {
        if(stopping || child==null)return;
        stopping=true;
        timeouts=0;
        power.Enabled=false;
        state.Text="Stopping";
        hint.Text="Closing the stream and host.";
        UpdateButtons();
        if(useService && !closing && !attaching) {
            try { child.StandardInput.WriteLine(Host.Json.Serialize(new{action="stop"}));child.StandardInput.Flush(); }
            catch(IOException){}
        }
        Detach();
    }
    /// <summary>Closing a dashboard link must never stop a service-owned stream.</summary>
    void Detach() {
        stopping=true;
        try{child.StandardInput.Close();}catch(IOException){}
    }
    /// <summary>Reset all device state when the associated child goes away.</summary>
    void ResetPanel() {
        timer.Stop();
        attaching=stopping=waiting=statusPending=false;
        queuedAction=null;
        requestId=null;
        pin.Clear();
        request.Text="Choose this PC in Moonlight to request a PIN.";
        devices.Items.Clear();
        devices.Items.Add("Start the host to view devices");
        devices.SelectedIndex=0;
        power.Enabled=network.Enabled=quality.Enabled=app.Enabled=true;
        state.Text="Offline";
        tray.Text=Brand.Product+" · Offline";
        hint.Text=useService?"Windows service   /   Streaming off":"Start the host to accept a connection.";
        power.Text="Start host";
        CheckDriver();
        UpdateButtons();
    }
    void Restore(){Show();WindowState=FormWindowState.Normal;Activate();}
    static Font Face(float size,bool bold){return new Font("Segoe UI",size,bold?FontStyle.Bold:FontStyle.Regular);}
    static void Rule(Control parent,int x,int y,int w){parent.Controls.Add(new Panel{Bounds=new Rectangle(x,y,w,1),BackColor=Field});}
    static Label LabelAt(Control parent,string text,int x,int y,int w,int h,float size,Color color,bool bold){
        var c=new Label{Text=text,Bounds=new Rectangle(x,y,w,h),ForeColor=color,BackColor=Color.Transparent,Font=Face(size,bold),AutoEllipsis=true,UseMnemonic=false};
        parent.Controls.Add(c);return c;
    }
    static Button ActionAt(Control parent,string text,int x,int y,int w,int h,bool gold){
        var c=new Button{Text=text,Bounds=new Rectangle(x,y,w,h),Font=Face(10.5f,true),BackColor=gold?Gold:Field,
            ForeColor=gold?Ink:TextColor,FlatStyle=FlatStyle.Flat,Cursor=Cursors.Hand};
        c.FlatAppearance.BorderSize=0;
        c.Paint+=(s,e)=>{
            if(!c.Enabled){
                using(var brush=new SolidBrush(Field))e.Graphics.FillRectangle(brush,c.ClientRectangle);
                TextRenderer.DrawText(e.Graphics,c.Text,c.Font,c.ClientRectangle,Muted,
                    TextFormatFlags.HorizontalCenter|TextFormatFlags.VerticalCenter|TextFormatFlags.SingleLine);
            }
        };
        parent.Controls.Add(c);return c;
    }
    ComboBox Picker(int x,int y,int w) {
        var c=new ComboBox{DropDownStyle=ComboBoxStyle.DropDownList,DrawMode=DrawMode.OwnerDrawFixed,
            FlatStyle=FlatStyle.Flat,Bounds=new Rectangle(x,y,w,36),BackColor=Field,ForeColor=TextColor,ItemHeight=29,Font=Face(10.5f,false)};
        c.DrawItem+=(s,e)=>{
            if(e.Index<0)return;
            var selected=(e.State&DrawItemState.Selected)!=0 && (e.State&DrawItemState.ComboBoxEdit)==0;
            using(var brush=new SolidBrush(selected?Gold:Field)) e.Graphics.FillRectangle(brush,e.Bounds);
            var b=e.Bounds; b.Inflate(-6,0);
            TextRenderer.DrawText(e.Graphics,c.GetItemText(c.Items[e.Index]),c.Font,b,!c.Enabled?Muted:selected?Ink:TextColor,
                TextFormatFlags.NoPrefix|TextFormatFlags.EndEllipsis|TextFormatFlags.VerticalCenter|TextFormatFlags.SingleLine);
        };
        Controls.Add(c);return c;
    }

    /// <summary>Run the interactive player app or the fixed, non-elevated session action.</summary>
    [STAThread] static int Main(string[] args) {
        if((args.Length==1 || args.Length==2) && args[0]=="--session")return Host.StartSession(args.Length==2 ? args[1] : "");
        if(args.Length==1 && args[0]=="--resume")return Host.StartSession("",true);
        if(args.Length==1 && args[0]=="--attach")return ServiceLink.Pump();
        if(args.Length!=0)return 2;
        bool first;
        using(var mutex=new Mutex(true,@"Local\"+Brand.Service+"-panel",out first)){
            if(!first)return 1;
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new Dashboard(Host.Home));
            return 0;
        }
    }
}
