# 13 x 13 dots: # bright, + quieter
I={}
def ic(n,t):
    L=t.split('\n')[1:]
    while len(L)>13 and not L[-1].strip(): L.pop()
    while len(L)<13: L.append('')
    assert len(L)==13,(n,len(L)); I[n]=[(l+' '*13)[:13] for l in L]
ic('fiddle','''
          ##
         ##
        +
  ### +#
 ##### 
 ###+##
  #+###
  +### 
 ###+##
####+##
 #####
  ###
''' + '\n')
ic('cello','''
      #
     ###
      #
      #
    ##+##
   ###+###
    ##+##
     #+#
    ##+##
   ###+###
   ###+###
    #####
      +''')
ic('spike','''
   # #
    ## #
    # +
    #  +
    #   +
    #    +
    #   +
    #  +
   ###+
  #####
  #####
   ###
    +''')
ic('lute','''
           ##
          ##+
         ##
        ##
   #####
  ######
 ### ###
###   ##
### # ##
###  ###
 ######
  ####
''' + '\n')
ic('zither','''

        +
  ###########
 # + + + + ##
 #+ + + + + #
 # + + + + +#
 #+ + + + + #
 ############
  #        #
  +        +


''')
ic('harp','''
   ##
  #  ####
 # +     ##
 # + +    #
 # + + +  #
 # + + + #
 # + + + #
 # + + +#
 # + + #
 # + +#
 # + #
 ###
 ####''')
ic('flute','''



           #
          ##
        ##
       #+
     ##
    #+
  ##
 #+
#

''')
ic('pipe','''
     ##
     #+
     ##
     ##
     #+
     ##
     #+
     ##
     #+
     ##
     #+
     ##
     ##''')
ic('reed','''
      #
      #
     +#+
     ###
     #+#
     ###
     #+#
     ###
     #+#
     ###
    #####
   #######
  #########''')
ic('horn','''

    ####
   #    #
  #  ##  #
  # #  # #
  # #  # #
  #  ##  #
   #    ##
    ######
       ####
      ######
     ########
''')
ic('trumpet','''


            #
           ##
#   + + + ###
#############
#   + + + ###
    # # #  ##
    #####   #


''' + '\n')
ic('bagpipe','''
      #    #
     #    #
    #    #
   #    #
  ########
 ##########
 ##########
 #########
  #######
    ##
    #+
    ##
    #+''')
ic('squeeze','''


  ##     ##
 ### + + ###
 ###+ + +###
 #+# + + #+#
 ###+ + +###
 #+# + + #+#
 ###+ + +###
 ### + + ###
  ##     ##

''')
ic('sheng','''
      #
    # #
    # # #
  # # # # #
  # # # # #
  # # # # #
  #########
 +#########
#+#########
 +#########
   #######
    #####
''' + '\n')
ic('voice','''
    ####
   #    #
  #      #
  #      #
  #      #  +
   #    #  +
    ####  +  
      
    ####
  ########
 ##########
############
''' + '\n')
ic('keys','''


 ###########
 #  # # #  #
 #  # # #  #
 #  # # #  #
 #  # # #  #
 #  + + +  #
 #  + + +  #
 #  + + +  #
 ###########

''')
ic('organ','''
          #
        # #
      # # #
    # # # #
  # # # # #
  # # # # #
  # # # # #
  # # # # #
  # # # # #
  +++++++++
  #########
  #########
''' + '\n')
ic('waves','''


   ##
  #  #
 #    #
 #    #     #
#      #    #
#      #    #
       #    #
        #  #
        #  #
         ##
''' + '\n')
ic('tape','''


 ###########
 #         #
 # ##   ## #
 ## # + # ##
 ## #+++# ##
 # ##   ## #
 #         #
 #  +++++  #
 ###########

''')
ic('hurdy','''
          #
          ##
         ##
   ######
  #++++##
 #++##++##
 #+#  #+##
 #+#  #+##
 #++##++##
  #++++##
   #####
  +
 ++''')
ic('saw','''
            #
           ##
          # #
         ## #
        ## #
       ## ##
      ##  #
    ##  ##
  ##   ##
 #   ##
 # ##
###
##''')
ic('glass','''
  #########
  #       #
  #+++++++#
   #+++++#
   #+++++#
    #+++#
     ###
      #
      #
      #
      #
    #####
   #######''')
ic('stage','''


    # # #
   #  #  #
 #  # # #  #
  # #   # #
 #  #   #  #

      #
     # #
      #

''')
ic('empty','''




    + + +

    +   +

    + + +



''')
MAP={'fiddle':'Solo violin,Solo viola,Irish fiddle,Village fiddle,Kontra,Hardanger fiddle,Nyckelharpa,Vielle,Rebec,Tagelharpa,Tape violins',
'cello':'Solo cello,Solo double bass,Viola da gamba,Basy,Gehu,Tape celli','spike':'Gaohu,Erhu,Zhonghu,Haegeum,Morin khuur,Ikh khuur,Kemenche,Kamancheh,Yayli tanbur,Sarangi,Esraj',
'lute':'Pipa,Ruan,Oud,Lute,Bouzouki,Tenor banjo,Sitar,Sarod,Tanpura','zither':'Guzheng,Yatga,Kantele,Qanun,Gayageum,Geomungo,Psaltery,Cimbalom,Guqin,Ajaeng','harp':'Harp,Wire-strung harp,Bray harp',
'flute':'Dizi,Limbe,Bansuri,Daegeum,Flute,Wooden flute,Tape flutes','pipe':'Xiao,Ney,Danso,Kaval,Fujara,Willow flute,Tin whistle,Low whistle,Recorder','reed':'Suona,Guan,Shehnai,Duduk,Zurna,Piri,Taepyeongso,Shawm,Crumhorn,Oboe,Bassoon,Clarinet',
'horn':'Solo horn,Solo tuba,Goat horn,Ever buree','trumpet':'Solo trumpet,Solo trombone,Lur','bagpipe':'Uilleann pipes,Bagpipe,Gajdy','squeeze':'Concertina,Button accordion,Harmonium','sheng':'Sheng',
'voice':'Throat singers,Long song,Sopranos,Altos,Tenors,Basses,Trebles,Balkan voices,Sean-nos singer,Pansori voice,Chant voices,Tape choir','keys':'Upright piano,Felt piano','organ':'Portative organ','waves':'Ondes Martenot,Theremin,String machine','hurdy':'Hurdy-gurdy','saw':'Musical saw','glass':'Glass harmonica'}
if __name__=='__main__':
    from PIL import Image,ImageDraw
    n=len(I); im=Image.new('RGB',(n//2*150+20,330),(44,47,50)); d=ImageDraw.Draw(im)
    for q,(k,L) in enumerate(I.items()):
        ox=10+(q%(n//2+n%2))*140; oy=10+(q//(n//2+n%2))*165
        for y,l in enumerate(L):
            for x,c in enumerate(l):
                if c!=' ': v=(238,238,236) if c=='#' else (130,135,138); d.rectangle([ox+x*9,oy+y*9,ox+x*9+6,oy+y*9+6],fill=v)
        # small, as it will be seen
        for y,l in enumerate(L):
            for x,c in enumerate(l):
                if c!=' ': v=(238,238,236) if c=='#' else (130,135,138); d.rectangle([ox+118+x*2-6,oy+y*2,ox+118+x*2+1-6,oy+y*2+1],fill=v)
        d.text((ox,oy+122),k,fill=(150,150,150))
    im.save('icons.png'); print(n)
