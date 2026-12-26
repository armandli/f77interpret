C     order and number of the calls in array constructors
      INTEGER NF, K(3)
      EXTERNAL NF
      COMMON /N/ I
      I = 100
      PRINT *, 'ITEMS'
      N = SUM([NF(3),NF(1),NF(2)])
      PRINT *, N
      PRINT *, 'LOOP: FIRST, LAST, STEP, ITEMS'
      N = SUM([(NF(I), I=NF(1),NF(5),NF(2)), NF(9)])
      PRINT *, N, I
      PRINT *, 'NESTED LOOPS'
      N = SUM([((NF(10*J+I), I=1,NF(J)), J=1,2)])
      PRINT *, N, I
      PRINT *, 'EXPRESSION'
      K = NF(1) + [NF(2),NF(3),NF(4)]*NF(5) - [(NF(I), I=6,8)]
      PRINT *, K
      PRINT *, 'NESTED'
      N = SUM([NF(SUM([NF(1),NF(2)])), [NF(4),NF(5)]])
      PRINT *, N
      PRINT *, 'NO CALLS'
      N = SIZE([NF(1),NF(2)]) + SIZE([(NF(I), I=1,4)])
      PRINT *, N, KIND([NF(1)]), LBOUND([NF(1)],1)
      PRINT *, 'NO TRIPS'
      N = SUM([(NF(I), I=1,0), NF(7)])
      PRINT *, N
      PRINT *, 'IN A CONDITION'
      IF (ANY([NF(1),NF(2)] .EQ. 2)) PRINT *, 'YES'
      END

C     sees the I of the main program
      INTEGER FUNCTION NF(L)
      COMMON /N/ I
      PRINT *, 'NF', L, I
      NF = L
      END
