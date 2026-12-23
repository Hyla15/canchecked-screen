#pragma once

// For the native tests: small files of the dashboard with something of everything in them.

namespace testsupport {

inline const char* const kSmallSignals = R"({"schema":1,"messages":[
{"id":768,"ext":false,"name":"A","dlc":8,"signals":[
 {"name":"RPM","start":0,"len":16,"order":"intel","signed":false,"type":"int","factor":1,"offset":0,"unit":"rpm","mux":null},
 {"name":"TPS","start":23,"len":12,"order":"motorola","signed":true,"type":"int","factor":0.1,"offset":-40,"unit":"%","mux":null}]},
{"id":772,"ext":false,"name":"B","dlc":8,"comment":"a \"b\" {[","signals":[
 {"name":"CLT","start":0,"len":32,"order":"intel","signed":true,"type":"float32","factor":0.5,"offset":0,"unit":"deg C","mux":null}]},
{"id":2,"ext":false,"name":"C","dlc":4,"signals":[
 {"name":"Mode","start":0,"len":4,"order":"intel","signed":false,"type":"int","factor":1,"offset":0,"unit":"","mux":null},
 {"name":"Mode2","start":8,"len":8,"order":"intel","signed":false,"type":"int","factor":2,"offset":0,"unit":"kph","mux":{"switch":"Mode","value":2}}]},
{"id":100,"ext":true,"name":"D","dlc":8,"signals":[
 {"name":"Wide","start":7,"len":64,"order":"motorola","signed":false,"type":"float64","factor":1,"offset":0,"unit":"psi","mux":null}]}]})";

inline const char* const kSmallMapping = R"({"schema":1,"channels":{
"rpm":{"msg":768,"ext":false,"signal":"RPM","auto":false,"convert":null},
"tps":{"msg":768,"ext":false,"signal":"TPS","convert":{"scale":0.5,"offset":1}},
"clt":{"msg":772,"ext":false,"signal":"CLT","convert":null},
"speed":{"msg":2,"ext":false,"signal":"Mode2","convert":null},
"batt":{"msg":1,"ext":false,"signal":"Text","convert":null},
"oil_temp":null},
"overrides":[{"msg":768,"ext":false,"signal":"TPS","set":{"start":16,"len":8,"order":"intel","signed":false,"type":"int","factor":0.4,"offset":2,"unit":"x"}},
{"msg":100,"ext":true,"signal":"Wide","set":{"msg":101,"ext":true}}],
"manual":[{"msg":1,"ext":false,"signal":"Text","dlc":8,"def":{"start":0,"len":8,"order":"intel","signed":false,"type":"int","factor":1,"offset":0,"unit":"V"}}]})";

// display.json with a page of each kind of item, and something in every field.
inline const char* const kFullScreen = R"({"schema":1,
"values":[{"key":"rpm","peak":"max","gaugeMin":0,"gaugeMax":7500,"gradient":{"on":"meter","points":[{"at":1000,"color":"#0000FF"},{"at":7000,"color":"#FF0000"}]},
  "alerts":[{"when":"above","limit":6800,"style":"flash","color":"#FF0000","text":"Shift"}]},
 {"key":"clt","label":"Water","showIn":"degF","decimals":1,"alerts":[{"when":"above","limit":105,"style":"screen","color":"#FF0000","text":"Hot","forMs":500,"keepMs":1000,"showMs":5000,"otherPages":false,"if":{"key":"rpm","when":"above","limit":500}},
  {"when":"below","limit":60,"style":"number","color":"#3080FF"}]},
 {"key":"afr","peak":"min","unit":"AFR"},{"key":"768:RPM","enabled":false,"auto":false},{"key":"speed","showIn":"mph"},{"key":"diff1","decimals":0},{"key":"g_total"},
 {"key":"protection_flags","alerts":[{"when":"bit","bit":3,"style":"background","color":"#FFFF00","text":"Bit"}]}],
"differences":[{"id":1,"a":"clt","b":"iat"}],
"pages":[
 {"layout":"big1small4","assign":"auto","settings":{"bigBar":true,"barMin":0,"barMax":7000},"styles":["both","gauge"],"labelAligns":["left"],"saved":{"grid6":{"assign":["rpm","","clt"],"settings":{}}},
  "background":{"type":"gif","file":"3","darken":40,"animal":"cat","animalSize":4},"theme":{"background":"#101010","value":"#FFEE00","label":"#808080","unit":"#BDBDBD","bar":"#9C9C9C","needle":"#FF4A1C"},"gaugeLook":{"design":"ring","band":"thick"}},
 {"layout":"grid6","assign":["rpm","clt","afr","speed","diff1","g_total"],"settings":{},"styles":["both","gauge","gauge"]},
 {"layout":"custom","assign":"auto","settings":{},"custom":{"mode":"free","w":466,"h":466,"items":[
  {"type":"value","key":"rpm","x":60,"y":80,"w":246,"h":240,"style":"both","look":{"design":"zones","arc":"270","scaleNumbers":false,"needle":"thin","colors":{"face":"none","fill":"#00FF00"},"opacity":{"track":50}},"zoneLow":2000,"zoneHigh":6000,"big":true,"bar":true,"barMin":0,"barMax":7000},
  {"type":"value","key":"clt","x":200,"y":200,"w":200,"h":180,"style":"both","look":{"design":"trio"},"parts":[{"label":"W"},{"key":"afr","gaugeMin":10,"gaugeMax":20,"color":"#112233"},{"key":"speed"}]},
  {"type":"value","key":"afr","x":20,"y":200,"w":140,"h":120,"style":"gauge","look":{"design":"middle"},"middle":14.7,"labelAlign":"right"},
  {"type":"value","key":"speed","x":120,"y":20,"w":140,"h":60,"style":"number","labelAlign":"left"},
  {"type":"status","x":180,"y":400,"w":106,"h":24},{"type":"clock","x":150,"y":20,"w":166,"h":56,"seconds":true,"hour12":false},
  {"type":"line","x":100,"y":233,"w":266,"h":4,"color":"#404040"},
  {"type":"text","x":100,"y":300,"w":100,"h":30,"text":"Oil \u00b0C","color":"#FFFFFF","align":"left","opacity":80},
  {"type":"icon","x":100,"y":340,"w":40,"h":40,"icon":"oil","color":"#FF0000"},{"type":"picture","x":200,"y":340,"w":60,"h":60,"file":"2"}]}},
 {"layout":"custom","assign":"auto","settings":{},"custom":{"mode":"easy","w":466,"h":466,"items":[
  {"type":"gmeter","x":20,"y":120,"w":200,"h":200,"range":1.5,"trail":3,"flip":true,"peaks":true},
  {"type":"graph","key":"rpm","x":230,"y":90,"w":200,"h":140,"seconds":30,"wide":true,"min":0,"max":8000,"helpAt":7000,"look":{"band":"thick"}},
  {"type":"graph","key":"clt","x":240,"y":240,"w":180,"h":180,"seconds":10,"helpKey":"iat"},
  {"type":"map","x":100,"y":300,"w":150,"h":150,"across":{"key":"rpm","points":[500,1000,2000,4000]},"up":{"key":"tps","points":[0,25,50,100]},"measured":"afr","target":"afr_target","targetAt":14.7,"trim":"771:Trim","trimForm":"percent0","stayMs":500,"low":10,"high":20,"warm":true,"warmKey":"clt","warmFrom":70,"shows":"percent","cells":4,"numbers":"on","bigNumber":true,"span":10,"goodAt":14.7,"wide":false}]}}],
"activePage":2,"pixelShift":true,"refresh":5,"pageRules":[{"key":"speed","when":"above","limit":5,"forMs":1000,"page":1}],
"theme":{"background":"#000000","value":"#FFFFFF","label":"#808080","unit":"#BDBDBD","bar":"#9C9C9C","needle":"#FF4A1C"},
"shiftLight":{"enabled":true,"rpm":6500,"shape":"ring","style":"solid"},"coldEngine":{"enabled":true,"key":"oil_temp","below":70,"rpm":4000,"color":"#378ADD"},
"startup":{"animation":"cat","seconds":3,"sweep":true},"units":{"temperature":"degF","pressure":"bar","speed":"mph"},"gaugeLook":{"design":"sport"},
"stillWhileDriving":{"enabled":true,"speed":10,"rpm":2500},"signalLostAlert":false,"log":{"auto":true,"minutes":15,"rate":10,"maxMB":4,"touch":true,"values":["rpm","clt","768:RPM"]}})";

}  // namespace testsupport
