refresh()
refresh()
assert(other.changes==0)
if step==0 or step==3 then
  assert(a.profile==2 and b.profile==2,"duas placas")
  assert(states[1].active and states[1].interfaces[1]=="8")
  a.profile=1
  refresh()
  assert(a.profile==2,"correção de troca externa")
  local absent=device("B",4,1)
  absent.unsupported=true
  list={a,absent,other}
  refresh()
  assert(absent.changes==0 and a.profile==2,"perfil ausente não altera outras placas")
  a.profile=1
  list={a,device("A",5,1)}
  refresh()
  assert(a.profile==1 and states[1]==nil,"não tocar em identidade ambígua")
elseif step==1 then
  assert(previous["serial:B"]=="HiFi","guardar restauração enquanto desconectada")
  list={a,b,other}
  refresh()
  refresh()
  assert(a.profile==2 and b.profile==1,"placa compartilhada")
  assert(previous["serial:A"]=="HiFi")
elseif step==2 then
  assert(a.profile==1,"restaurar após último vínculo")
  assert(previous["serial:A"]==nil)
end
