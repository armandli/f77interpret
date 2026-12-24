      INTEGER A(3),I,J,K,N,LBL
      LOGICAL L
      A(1)=1
      A(2)=0
      A(3)=2
      N=0
      DO 10 I=1,3
      IF (A(I).EQ.0) GO TO 10
      DO 10 J=1,2
  10  N=N+1
      PRINT *,N,I,J
      N=0
      DO 20 I=1,4
      IF (I.EQ.2) GO TO 20
      DO 20 J=1,3
      IF (J.EQ.2) GO TO 20
      DO 20 K=1,3
      IF (K.EQ.I) GOTO 20
      N=N+10
  20  N=N+1
      PRINT *,N,I,J,K
      ASSIGN 30 TO LBL
      GO TO LBL
      PRINT *,'NOT HERE'
  30  PRINT *,'30'
      ASSIGN 40 TO LBL
      GO TO LBL,(30,40)
  40  PRINT *,'40'
      I=0
      DO WHILE (I.LT.5)
        I=I+1
        IF (I.EQ.3) GO TO 50
        PRINT *,I
      END DO
  50  CONTINUE
      IF (I.EQ.1) THEN
        PRINT *,'A'
      ELSE IF (I.EQ.3) THEN
        PRINT *,'B'
        IF (N.GT.0) THEN
          PRINT *,'C'
          GO TO 60
        END IF
        PRINT *,'X'
      ELSE
        PRINT *,'D'
  60  END IF
      L=.FALSE.
      IF (L) PRINT *,'NO'
      IF (.NOT.L) PRINT *,'YES'
      I=2
      GO TO (70,80,90) I
  70  PRINT *,70
  80  PRINT *,80
  90  PRINT *,90
      N=0
 100  N=N+1
      IF (N-5) 100,110,110
 110  PRINT *,N
      DO 120 I=1,3
      IF (I.EQ.2) GO TO 120
      PRINT *,I
 120  IF (I.EQ.3) PRINT *,'LAST'
      DO 130, I=1,2
      DO 130, WHILE (N.GT.0)
      N=N-1
 130  PRINT *,I,N
 140  END
