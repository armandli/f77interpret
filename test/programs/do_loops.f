      INTEGER A(3),I,N
      INTEGER*1 B,LIM
      REAL X
      DOUBLE PRECISION D
      DO 10 I=1,3
 10   A(I)=I
      I=99
      PRINT *,(A(I),I=1,3)
      PRINT *,I
      PRINT *,(I,I=5,1,-2),(X,X=1,2,.25)
      PRINT *,I,X
      DO 20 I=1,0
 20   CONTINUE
      PRINT *,I
      DO 30 I=10,1,-3
 30   CONTINUE
      PRINT *,I
      N=0
      DO 40 X=0.0,1.0,0.1
 40   N=N+1
      PRINT *,N,X
      N=0
      DO 50 D=0.0D0,1.0D0,0.1D0
 50   N=N+1
      PRINT *,N,D
      N=0
      DO 60 X=1.0,0.0,-0.3
 60   N=N+1
      PRINT *,N,X
      N=0
      LIM=126
      DO 70 B=120,LIM
 70   N=N+1
      PRINT *,N,B
      N=0
      I=200
      DO 80 B=1,I
 80   N=N+1
      PRINT *,N,B
      N=0
      DO 90 I=2147483645,2147483646
 90   N=N+1
      PRINT *,N,I
      N=0
      DO 91 I=2147483640,2147483647,3
 91   N=N+1
      PRINT *,N,I
      N=0
      DO 92 I=1.9,5.9
 92   N=N+1
      PRINT *,N,I
      N=0
      DO 93 I=1,5,1.9
 93   N=N+1
      PRINT *,N,I
      N=0
      DO 94 I=-2147483647-1,2147483647,1000000000
 94   N=N+1
      PRINT *,N,I
      END
