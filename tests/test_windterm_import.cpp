#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

#include "qwowindtermsessionparser.h"
#include "qwocrtsessionparser.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(bool cond, const char *desc)
{
    if(cond) {
        g_pass++;
    }else{
        g_fail++;
        std::fprintf(stderr, "FAIL: %s\n", desc);
    }
}

static bool writeUtf8File(const QString &path, const QByteArray &data)
{
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QFile f(path);
    if(!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const bool ok = (f.write(data) == data.size());
    f.close();
    return ok;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // 1. Multi-protocol WindTerm user.sessions JSON array + group normalization + encoding + memo + serial + skipping Shell/folder
    {
        const QByteArray json = QByteArray(
            "[\n"
            "  {\n"
            "    \"session.uuid\": \"{11111111-1111-1111-1111-111111111111}\",\n"
            "    \"session.label\": \"Bastion-01\",\n"
            "    \"session.group\": \"/Production/Core\",\n"
            "    \"session.protocol\": \"SSH\",\n"
            "    \"session.target\": \"ops@10.0.0.10:2222\",\n"
            "    \"session.description\": \"Primary jump host\",\n"
            "    \"terminal.encoding\": \"UTF-8\"\n"
            "  },\n"
            "  {\n"
            "    \"session.uuid\": \"{22222222-2222-2222-2222-222222222222}\",\n"
            "    \"session.label\": \"App-GBK\",\n"
            "    \"session.group\": \"\\\\Production\\\\Apps\\\\\",\n"
            "    \"session.protocol\": \"SSH2\",\n"
            "    \"session.target\": \"deploy@10.0.1.20\",\n"
            "    \"session.port\": 2200,\n"
            "    \"session.jumpServer\": \"{11111111-1111-1111-1111-111111111111}\",\n"
            "    \"session.note\": \"Legacy GBK service\",\n"
            "    \"terminal.encoding\": \"GB18030\"\n"
            "  },\n"
            "  {\n"
            "    \"session.label\": \"Files-SFTP\",\n"
            "    \"session.group\": [\"Team\", \"Storage\"],\n"
            "    \"session.protocol\": \"SFTP\",\n"
            "    \"session.jumpServer\": \"{11111111-1111-1111-1111-111111111111}\",\n"
            "    \"session.target\": \"sftp://fileadm@10.0.2.30:2223/data\"\n"
            "  },\n"
            "  {\n"
            "    \"session.label\": \"Switch-Telnet\",\n"
            "    \"session.protocol\": \"Telnet\",\n"
            "    \"session.target\": \"192.168.1.254\"\n"
            "  },\n"
            "  {\n"
            "    \"session.label\": \"Legacy-RLogin\",\n"
            "    \"session.protocol\": \"RLogin\",\n"
            "    \"session.target\": \"admin@192.168.2.5\"\n"
            "  },\n"
            "  {\n"
            "    \"session.label\": \"Win-RDP\",\n"
            "    \"session.protocol\": \"RDP\",\n"
            "    \"session.target\": \"Administrator@10.1.1.50\"\n"
            "  },\n"
            "  {\n"
            "    \"session.label\": \"Desktop-VNC\",\n"
            "    \"session.protocol\": \"VNC\",\n"
            "    \"session.target\": \"10.1.1.60:5901\"\n"
            "  },\n"
            "  {\n"
            "    \"session.label\": \"Cisco-Console\",\n"
            "    \"session.group\": \"Network/Serial\",\n"
            "    \"session.protocol\": \"Serial\",\n"
            "    \"session.target\": \"COM5\",\n"
            "    \"serial.baudRate\": 115200,\n"
            "    \"serial.dataBits\": 8,\n"
            "    \"serial.parity\": \"Even\",\n"
            "    \"serial.stopBits\": \"2\",\n"
            "    \"serial.flowControl\": \"RTS/CTS\"\n"
            "  },\n"
            "  {\n"
            "    \"session.label\": \"Local PowerShell\",\n"
            "    \"session.protocol\": \"Shell\",\n"
            "    \"session.target\": \"powershell.exe\"\n"
            "  },\n"
            "  {\n"
            "    \"session.label\": \"FolderOnly\",\n"
            "    \"session.group\": \"Production\"\n"
            "  }\n"
            "]\n"
        );

        const WindTermSessionParser::ParseResult res = WindTermSessionParser::parseJsonBytes(json);
        check(res.warnings.isEmpty(), "multi-protocol parse has no warnings");
        check(res.totalEntries == 10, "totalEntries == 10");
        check(res.sessions.size() == 8, "parsed 8 remote/serial sessions");
        check(res.skippedLocalOrUnsupported == 2, "skipped 2 entries (Shell + folder placeholder)");
        check(res.skippedInvalid == 0, "skippedInvalid == 0");

        // Bastion SSH
        const HostInfo &h0 = res.sessions[0];
        check(h0.type == SshWithSftp, "h0 is SshWithSftp");
        check(h0.name == "Bastion-01", "h0 name");
        check(h0.group == "Production/Core", "h0 normalized group");
        check(h0.user == "ops", "h0 user");
        check(h0.host == "10.0.0.10", "h0 host");
        check(h0.port == 2222, "h0 port from target");
        check(h0.memo == "Primary jump host", "h0 memo");
        check(h0.password.isEmpty(), "h0 password never imported");
        check(h0.configure(SshWithSftp).value("textCodec").toString() == "UTF-8", "h0 textCodec UTF-8");

        // App-GBK SSH with UUID jumpServer & explicit port overriding default
        const HostInfo &h1 = res.sessions[1];
        check(h1.type == SshWithSftp, "h1 SSH2 mapped to SshWithSftp");
        check(h1.group == "Production/Apps", "h1 backslashes & trailing slash normalized");
        check(h1.user == "deploy" && h1.host == "10.0.1.20" && h1.port == 2200, "h1 user/host/port");
        check(h1.proxyJump == "Bastion-01", "h1 UUID jumpServer resolved to Bastion-01");
        check(h1.memo == "Legacy GBK service", "h1 note mapped to memo");
        check(h1.configure(SshWithSftp).value("textCodec").toString() == "GB18030", "h1 textCodec GB18030");
        check(h1.configure(SshWithSftp).value("textcodec").toString() == "GB18030", "h1 lowercase textcodec set");

        // SFTP with array group and scheme URL
        const HostInfo &h2 = res.sessions[2];
        check(h2.type == SftpOnly, "h2 SftpOnly");
        check(h2.proxyJump == "Bastion-01", "SFTP retains the SSH jump server by UUID");
        check(h2.group == "Team/Storage", "h2 JSON array group normalized");
        check(h2.user == "fileadm" && h2.host == "10.0.2.30" && h2.port == 2223, "h2 sftp:// target parsed");

        // Telnet default port 23 & default group
        const HostInfo &h3 = res.sessions[3];
        check(h3.type == Telnet && h3.host == "192.168.1.254" && h3.port == 23, "h3 Telnet default 23");
        check(h3.group == "Default", "h3 missing group defaults to Default");

        // RLogin default port 513
        const HostInfo &h4 = res.sessions[4];
        check(h4.type == RLogin && h4.user == "admin" && h4.port == 513, "h4 RLogin default 513");

        // RDP default port 3389
        const HostInfo &h5 = res.sessions[5];
        check(h5.type == Mstsc && h5.user == "Administrator" && h5.host == "10.1.1.50" && h5.port == 3389, "h5 RDP 3389");

        // VNC explicit port 5901
        const HostInfo &h6 = res.sessions[6];
        check(h6.type == Vnc && h6.host == "10.1.1.60" && h6.port == 5901, "h6 VNC 5901");

        // Serial parameters
        const HostInfo &h7 = res.sessions[7];
        check(h7.type == SerialPort && h7.host == "COM5" && h7.port == 0, "h7 Serial COM5");
        check(h7.baudRate == "115200", "h7 baudRate 115200");
        check(h7.dataBits == "8", "h7 dataBits 8");
        check(h7.parity == "Even", "h7 parity Even");
        check(h7.stopBits == "2", "h7 stopBits 2");
        check(h7.flowControl == "RTS/CTS", "h7 flowControl RTS/CTS");
    }

    // 2. Complex target formats: email username, IPv6 bracket/bare, encrypted user filtering, duplicate labels, UTF-8 BOM + wrapper
    {
        QByteArray bomJson("\xEF\xBB\xBF", 3);
        bomJson.append(
            "{\n"
            "  \"sessions\": [\n"
            "    {\n"
            "      \"session.label\": \"Web\",\n"
            "      \"session.protocol\": \"SSH\",\n"
            "      \"session.target\": \"alice@corp.example@10.20.30.40:2202\"\n"
            "    },\n"
            "    {\n"
            "      \"session.label\": \"Web\",\n"
            "      \"session.protocol\": \"SSH\",\n"
            "      \"session.target\": \"[2001:db8::1]:2222\",\n"
            "      \"session.user\": \"root\"\n"
            "    },\n"
            "    {\n"
            "      \"session.protocol\": \"SSH\",\n"
            "      \"session.target\": \"2001:db8::2\",\n"
            "      \"session.user\": \"$2a$10$encryptedBlobShouldBeIgnored1234567890\"\n"
            "    },\n"
            "    {\n"
            "      \"session.label\": \"NoHostInvalid\",\n"
            "      \"session.protocol\": \"SSH\",\n"
            "      \"session.target\": \"\"\n"
            "    }\n"
            "  ]\n"
            "}\n"
        );

        const WindTermSessionParser::ParseResult res = WindTermSessionParser::parseJsonBytes(bomJson);
        check(res.warnings.isEmpty(), "BOM + sessions wrapper parse has no warnings");
        check(res.sessions.size() == 3, "3 valid sessions, 1 invalid skipped");
        check(res.skippedInvalid == 1, "skippedInvalid == 1 for empty host");

        check(res.sessions[0].name == "Web", "first duplicate keeps Web");
        check(res.sessions[0].user == "alice@corp.example", "email-style username parsed via lastIndexOf('@')");
        check(res.sessions[0].host == "10.20.30.40" && res.sessions[0].port == 2202, "email-user host/port");

        check(res.sessions[1].name == "Web (2)", "second duplicate disambiguated to Web (2)");
        check(res.sessions[1].host == "2001:db8::1" && res.sessions[1].port == 2222 && res.sessions[1].user == "root", "IPv6 bracket+port+user");

        check(res.sessions[2].host == "2001:db8::2" && res.sessions[2].port == 22, "bare IPv6 default port 22");
        check(res.sessions[2].user.isEmpty(), "encrypted-looking user blob ignored");
        check(res.sessions[2].name == "2001:db8::2", "missing label falls back to host");
    }

    // 3. Directory discovery & cross-file jumpServer resolution + ignoring system.sessions and backup/
    {
        QTemporaryDir tmp;
        check(tmp.isValid(), "QTemporaryDir created");

        const QString base = tmp.path();
        const QString termDir = base + "/profiles/default.v10/terminal";
        check(writeUtf8File(termDir + "/user.sessions",
            "[\n"
            "  {\"session.uuid\":\"u-jump\",\"session.label\":\"JumpMain\",\"session.protocol\":\"SSH\",\"session.target\":\"jump@10.9.0.1\"}\n"
            "]\n"), "write user.sessions");
        check(writeUtf8File(termDir + "/user.sessions.d/extra.sessions",
            "[\n"
            "  {\"session.label\":\"BehindJump\",\"session.protocol\":\"SSH\",\"session.target\":\"app@10.9.0.2\",\"session.jumpServer\":\"u-jump\"}\n"
            "]\n"), "write extra.sessions");
        // Must be ignored
        check(writeUtf8File(termDir + "/system.sessions",
            "[{\"session.label\":\"SystemIgnored\",\"session.protocol\":\"SSH\",\"session.target\":\"1.1.1.1\"}]\n"), "write system.sessions");
        check(writeUtf8File(termDir + "/backup/user.sessions",
            "[{\"session.label\":\"BackupIgnored\",\"session.protocol\":\"SSH\",\"session.target\":\"2.2.2.2\"}]\n"), "write backup/user.sessions");

        const QStringList discovered = WindTermSessionParser::discoverSessionFiles(base);
        check(discovered.size() == 2, "discoverSessionFiles finds user.sessions + extra.sessions, ignores system.sessions & backup/");

        const WindTermSessionParser::ParseResult dirRes = WindTermSessionParser::parseFromPath(base);
        check(dirRes.warnings.isEmpty(), "parseFromPath(dir) has no warnings");
        check(dirRes.filesScanned == 2, "filesScanned == 2");
        check(dirRes.sessions.size() == 2, "2 sessions merged across directory");

        QString resolvedJump;
        for(int i = 0; i < dirRes.sessions.size(); ++i) {
            if(dirRes.sessions[i].name == "BehindJump") {
                resolvedJump = dirRes.sessions[i].proxyJump;
            }
        }
        check(resolvedJump == "JumpMain", "cross-file jumpServer UUID resolved to JumpMain");
    }

    // 4. Malformed JSON produces error warning
    {
        const WindTermSessionParser::ParseResult bad = WindTermSessionParser::parseJsonBytes("{not valid json");
        check(bad.sessions.isEmpty() && !bad.warnings.isEmpty(), "malformed JSON returns empty sessions with warning");
    }

    {
        const auto parsed = WindTermSessionParser::parseJsonBytes(R"([
            {"session.protocol":"SFTP","session.target":"files","session.jumpServer":"missing"},
            {"session.protocol":"SSH","session.target":"jump","session.label":"Bastion"},
            {"session.protocol":"SFTP","session.target":"private","session.jumpServer":"Bastion"}
        ])");
        check(parsed.skippedInvalid == 1 && parsed.warnings.size() == 1 && parsed.sessions.size() == 2,
              "Unresolved jump server must not silently become a direct connection");
        check(parsed.sessions.last().proxyJump == "Bastion", "SFTP resolves jump server by label");
    }

    // 5. Conflict policy: Skip, Overwrite, KeepBoth (with proxyJump update and no collision with later unrenamed items)
    {
        QList<HostInfo> incoming;
        HostInfo bastion;
        bastion.type = SshWithSftp;
        bastion.name = "Bastion";
        bastion.host = "10.0.0.1";
        bastion.port = 22;

        HostInfo bastion2;
        bastion2.type = SshWithSftp;
        bastion2.name = "Bastion (2)";
        bastion2.host = "10.0.0.2";
        bastion2.port = 22;

        HostInfo app;
        app.type = SshWithSftp;
        app.name = "App";
        app.host = "10.0.0.3";
        app.port = 22;
        app.proxyJump = "Bastion";

        incoming << bastion << bastion2 << app;

        QSet<QString> existing;
        existing.insert("Bastion");

        // Skip
        int skipped = 0;
        const QList<HostInfo> skipPlan = WindTermSessionParser::applyConflictPolicy(
            incoming, existing, WindTermSessionParser::ConflictSkip, &skipped);
        check(skipped == 1 && skipPlan.size() == 2, "ConflictSkip skips existing Bastion");
        check(skipPlan[1].proxyJump == "Bastion", "ConflictSkip keeps proxyJump pointing to existing Bastion");

        // Overwrite
        skipped = -1;
        const QList<HostInfo> owPlan = WindTermSessionParser::applyConflictPolicy(
            incoming, existing, WindTermSessionParser::ConflictOverwrite, &skipped);
        check(skipped == 0 && owPlan.size() == 3 && owPlan[0].name == "Bastion", "ConflictOverwrite keeps original name");

        // KeepBoth: Bastion must NOT collide with incoming "Bastion (2)", so Bastion -> "Bastion (3)" and App.proxyJump -> "Bastion (3)"
        skipped = -1;
        const QList<HostInfo> kbPlan = WindTermSessionParser::applyConflictPolicy(
            incoming, existing, WindTermSessionParser::ConflictKeepBoth, &skipped);
        check(skipped == 0 && kbPlan.size() == 3, "ConflictKeepBoth keeps all 3");
        check(kbPlan[0].name == "Bastion (3)", "ConflictKeepBoth avoids stealing later incoming name Bastion (2)");
        check(kbPlan[1].name == "Bastion (2)", "ConflictKeepBoth preserves unconflicted Bastion (2)");
        check(kbPlan[2].proxyJump == "Bastion (3)", "ConflictKeepBoth updates App.proxyJump to renamed Bastion (3)");
    }

    // 6. SecureCRT Sessions directory (.ini): SSH2 custom [SSH2] Port, Serial, multi-level nested groups, dots in filename, description, encoding
    {
        QTemporaryDir tmp;
        check(tmp.isValid(), "CRT QTemporaryDir created");
        const QString root = tmp.path();

        // Root-level SSH2 with dots in name and custom [SSH2] Port=000008ae (2222) while D:"Port"=00000016 (22)
        check(writeUtf8File(root + "/10.190.1.5.ini",
            "S:\"Protocol Name\"=SSH2\r\n"
            "S:\"Hostname\"=10.190.1.5\r\n"
            "S:\"Username\"=netadmin\r\n"
            "D:\"Port\"=00000016\r\n"
            "D:\"[SSH2] Port\"=000008ae\r\n"
            "S:\"Password V2\"=02:encryptedSecretShouldBeIgnored\r\n"
            "S:\"Character Encoding\"=GB18030\r\n"
            "Z:\"Description\"=00000002\r\n"
            " Core router\r\n"
            " Rack A3\r\n"), "write CRT root SSH2 ini");

        // Multi-level nested folder: Prod/DC1/Switches/Core-SW1.ini (SSH2 custom port 22022 = 0x5606)
        check(writeUtf8File(root + "/Prod/DC1/Switches/Core-SW1.ini",
            "S:\"Protocol Name\"=SSH2\r\n"
            "S:\"Hostname\"=10.20.30.40\r\n"
            "S:\"Username\"=ops\r\n"
            "D:\"[SSH2] Port\"=00005606\r\n"), "write CRT nested SSH2 ini");

        // Duplicate leaf name in another nested branch: Lab/Switches/Core-SW1.ini
        check(writeUtf8File(root + "/Lab/Switches/Core-SW1.ini",
            "S:\"Protocol Name\"=Telnet\r\n"
            "S:\"Hostname\"=192.168.50.1\r\n"
            "D:\"Port\"=00000909\r\n"), "write CRT dup-name Telnet ini");

        // Serial session in nested group: Network/Console/Cisco-COM7.ini
        // Baud 115200 = 0x1c200, Data 8, Parity 2 (Even), Stop 2 (2), RTS/CTS=1
        check(writeUtf8File(root + "/Network/Console/Cisco-COM7.ini",
            "S:\"Protocol Name\"=Serial\r\n"
            "S:\"Com Port\"=COM7\r\n"
            "D:\"Baud Rate\"=0001c200\r\n"
            "D:\"Data Bits\"=00000008\r\n"
            "D:\"Parity\"=00000002\r\n"
            "D:\"Stop Bits\"=00000002\r\n"
            "D:\"RTS/CTS Flow Control\"=00000001\r\n"
            "D:\"XON/XOFF Flow Control\"=00000000\r\n"), "write CRT Serial ini");

        // Metadata / Default files must be skipped
        check(writeUtf8File(root + "/Default.ini",
            "S:\"Protocol Name\"=SSH2\r\nS:\"Hostname\"=should-skip\r\n"), "write Default.ini");
        check(writeUtf8File(root + "/Prod/__FolderData__.ini",
            "S:\"Protocol Name\"=SSH2\r\nS:\"Hostname\"=should-skip\r\n"), "write __FolderData__.ini");

        const SecureCRTSessionParser::ParseResult crtDir = SecureCRTSessionParser::parseSessionsDirectory(root);
        check(crtDir.warnings.isEmpty(), "CRT dir parse has no warnings");
        check(crtDir.sessions.size() == 4, "CRT dir parsed 4 sessions (skipped Default & __FolderData__)");

        QMap<QString, HostInfo> byName;
        for(int i = 0; i < crtDir.sessions.size(); ++i) {
            byName.insert(crtDir.sessions.at(i).name, crtDir.sessions.at(i));
        }

        check(byName.contains("10.190.1.5"), "CRT filename with dots preserved via completeBaseName");
        const HostInfo sRoot = byName.value("10.190.1.5");
        check(sRoot.type == SshWithSftp && sRoot.port == 2222, "CRT SSH2 uses [SSH2] Port (2222) over Port (22)");
        check(sRoot.group == "Default", "CRT root-level session maps to Default group");
        check(sRoot.user == "netadmin" && sRoot.password.isEmpty(), "CRT user preserved and password never imported");
        check(sRoot.memo == "Core router\nRack A3", "CRT multi-line Z:Description imported to memo");
        check(sRoot.configure(SshWithSftp).value("textCodec").toString() == "GB18030", "CRT Character Encoding imported");

        // Check nested groups & duplicate name disambiguation
        bool foundProdSw = false, foundLabSw = false;
        for(int i = 0; i < crtDir.sessions.size(); ++i) {
            const HostInfo &h = crtDir.sessions.at(i);
            if(h.group == "Prod/DC1/Switches" && h.host == "10.20.30.40" && h.port == 22022) {
                foundProdSw = true;
            }
            if(h.group == "Lab/Switches" && h.type == Telnet && h.port == 2313) {
                foundLabSw = true;
            }
        }
        check(foundProdSw, "CRT multi-level group Prod/DC1/Switches + custom SSH2 port 22022");
        check(foundLabSw, "CRT duplicate leaf name in Lab/Switches preserved with Telnet custom port 2313");

        check(byName.contains("Cisco-COM7"), "CRT Serial session parsed");
        const HostInfo sSer = byName.value("Cisco-COM7");
        check(sSer.type == SerialPort && sSer.host == "COM7" && sSer.port == 0, "CRT Serial COM7");
        check(sSer.group == "Network/Console", "CRT Serial nested group Network/Console");
        check(sSer.baudRate == "115200" && sSer.dataBits == "8" && sSer.parity == "Even"
              && sSer.stopBits == "2" && sSer.flowControl == "RTS/CTS",
              "CRT Serial baud/data/parity/stop/flow parsed from hex DWORDs");
    }

    // 7. SecureCRT XML export: SSH2 [SSH2] Port (decimal), Serial, multi-level nested groups, empty folders, description
    {
        const QByteArray xml(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<VanDyke version=\"3.0\">\n"
            "  <key name=\"Sessions\">\n"
            "    <key name=\"Default\">\n"
            "      <string name=\"Protocol Name\">SSH2</string>\n"
            "      <string name=\"Hostname\">ignored</string>\n"
            "    </key>\n"
            "    <key name=\"EmptyFolder\"/>\n"
            "    <key name=\"RegionA\">\n"
            "      <key name=\"Core\">\n"
            "        <key name=\"Edge-SSH2\">\n"
            "          <string name=\"Protocol Name\">SSH2</string>\n"
            "          <string name=\"Hostname\">172.16.0.10</string>\n"
            "          <string name=\"Username\">admin</string>\n"
            "          <dword name=\"[SSH2] Port\">22222</dword>\n"
            "          <string name=\"Character Encoding\">UTF-8</string>\n"
            "          <multisz name=\"Description\">\n"
            "            <string>Edge firewall</string>\n"
            "          </multisz>\n"
            "        </key>\n"
            "        <key name=\"Console-COM4\">\n"
            "          <string name=\"Protocol Name\">Serial</string>\n"
            "          <string name=\"Com Port\">COM4</string>\n"
            "          <dword name=\"Baud Rate\">9600</dword>\n"
            "          <dword name=\"Data Bits\">8</dword>\n"
            "          <dword name=\"Parity\">1</dword>\n"
            "          <dword name=\"Stop Bits\">0</dword>\n"
            "          <dword name=\"XON/XOFF Flow Control\">1</dword>\n"
            "        </key>\n"
            "      </key>\n"
            "    </key>\n"
            "  </key>\n"
            "</VanDyke>\n"
        );

        const SecureCRTSessionParser::ParseResult crtXml = SecureCRTSessionParser::parseXmlBytes(xml);
        check(crtXml.warnings.isEmpty(), "CRT XML parse has no warnings");
        check(crtXml.sessions.size() == 2, "CRT XML parsed 2 sessions (skipped Default & EmptyFolder)");
        check(crtXml.sessions[0].name == "Edge-SSH2"
              && crtXml.sessions[0].group == "RegionA/Core"
              && crtXml.sessions[0].port == 22222
              && crtXml.sessions[0].memo == "Edge firewall",
              "CRT XML SSH2 nested group RegionA/Core + [SSH2] Port 22222 + Description");
        check(crtXml.sessions[1].name == "Console-COM4"
              && crtXml.sessions[1].type == SerialPort
              && crtXml.sessions[1].group == "RegionA/Core"
              && crtXml.sessions[1].host == "COM4"
              && crtXml.sessions[1].baudRate == "9600"
              && crtXml.sessions[1].parity == "Odd"
              && crtXml.sessions[1].stopBits == "1"
              && crtXml.sessions[1].flowControl == "XON/XOFF",
              "CRT XML Serial session parameters + nested group");
    }

    // 8. Terminal type ($TERM) mapping in SecureCRT (.ini & .xml) and WindTerm imports
    {
        QTemporaryDir crtTmp;
        check(crtTmp.isValid(), "CRT termType QTemporaryDir created");
        check(writeUtf8File(crtTmp.path() + "/Switch-VT100.ini",
            "S:\"Protocol Name\"=SSH2\r\n"
            "S:\"Hostname\"=10.1.1.1\r\n"
            "S:\"Username\"=netadmin\r\n"
            "D:\"[SSH2] Port\"=00000016\r\n"
            "S:\"Emulation\"=VT100\r\n"), "write CRT Emulation=VT100 ini");
        const SecureCRTSessionParser::ParseResult iniRes =
            SecureCRTSessionParser::parseSessionsDirectory(crtTmp.path());
        check(iniRes.sessions.size() == 1
                  && iniRes.sessions[0].configure(SshWithSftp).value("termType").toString() == "vt100",
              "CRT INI Emulation=VT100 maps to termType=vt100");

        const QByteArray crtXmlTerm(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<VanDyke version=\"3.0\">\n"
            "  <key name=\"Sessions\">\n"
            "    <key name=\"Legacy-Telnet\">\n"
            "      <string name=\"Protocol Name\">Telnet</string>\n"
            "      <string name=\"Hostname\">10.1.1.2</string>\n"
            "      <string name=\"Emulation\">Dumb</string>\n"
            "    </key>\n"
            "    <key name=\"Console-COM9\">\n"
            "      <string name=\"Protocol Name\">Serial</string>\n"
            "      <string name=\"Com Port\">COM9</string>\n"
            "      <string name=\"Emulation\">VT100</string>\n"
            "    </key>\n"
            "  </key>\n"
            "</VanDyke>\n"
        );
        const SecureCRTSessionParser::ParseResult xmlRes =
            SecureCRTSessionParser::parseXmlBytes(crtXmlTerm);
        check(xmlRes.sessions.size() == 2
                  && xmlRes.sessions[0].configure(Telnet).value("termType").toString() == "dumb",
              "CRT XML Emulation=Dumb maps to Telnet termType=dumb");
        check(!xmlRes.sessions[1].configure(SerialPort).contains("termType"),
              "CRT Serial session does not store wire $TERM termType");

        HostInfo customCrt;
        customCrt.type = Telnet;
        SecureCRTSessionParser::Detail::applyCrtEmulation(&customCrt, " MyTerm ");
        check(customCrt.configure(Telnet).value("termType").toString() == "MyTerm",
              "Custom SecureCRT terminal names retain case");
        const auto customWt = WindTermSessionParser::parseJsonBytes(
            R"([{"session.protocol":"SSH","session.target":"10.2.2.4","terminal.term":" MyTerm "}])");
        check(customWt.sessions.size() == 1
                  && customWt.sessions[0].configure(SshWithSftp).value("termType").toString() == "MyTerm",
              "Custom WindTerm terminal names retain case");

        const QByteArray wtJson(
            "[\n"
            "  {\"session.protocol\":\"SSH\",\"session.target\":\"10.2.2.2\",\"session.label\":\"WT-VT220\",\"terminal.term\":\"VT220\"},\n"
            "  {\"session.protocol\":\"Telnet\",\"session.target\":\"10.2.2.3\",\"session.label\":\"WT-Default\",\"terminal.term\":\"Default\"}\n"
            "]\n"
        );
        const WindTermSessionParser::ParseResult wtRes = WindTermSessionParser::parseJsonBytes(wtJson);
        check(wtRes.sessions.size() == 2
                  && wtRes.sessions[0].configure(SshWithSftp).value("termType").toString() == "vt220",
              "WindTerm terminal.term=VT220 maps to termType=vt220");
        check(!wtRes.sessions[1].configure(Telnet).contains("termType"),
              "WindTerm terminal.term=Default leaves termType unset for default fallback");
    }

    std::printf("test_windterm_import: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
