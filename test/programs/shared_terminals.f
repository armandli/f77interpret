C     Several DO loops share a terminal statement and branch to it from
C     every level (ADR-034). The output is gfortran's for the same program
C     with a terminal statement of its own for each loop.
      INTEGER A(3)
      INTEGER*8 M8
      DO 5 I=1,3
    5 A(I)=I*7
      N=0
      DO 10 I=1,4
      N=N+100
      IF (I.EQ.2) GO TO 10
      DO 10 J=1,3
      IF (J.EQ.2) GO TO 10
      IF (I.EQ.3) GO TO (20,10),J
   20 DO 10 K=1,3
      IF (K.EQ.2) GO TO 10
      N=N+1
   10 PRINT *,N,I,(A(M),M=1,3),((M8,M8=1,2),M=1,2)
      PRINT *,I,N
      DO 30 I=1,3
      IF (I-2) 25,30,25
   25 W=2
      DO 30 WHILE (W.GT.0)
      W=W-1
      IF (W.EQ.1) GO TO 30
      DO 30 X=0.,1.,.5
      N=N+1
   30 IF (N.GT.0) N=N+1000
      PRINT *,I,W,N
      END
