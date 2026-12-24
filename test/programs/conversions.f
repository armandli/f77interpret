      INTEGER*1 I1
      INTEGER*2 I2
      INTEGER I4
      INTEGER*8 I8
      REAL R(12)
      DOUBLE PRECISION D(12)
      INTEGER J
      LOGICAL L
      LOGICAL*1 L1
      R(1)=1E10
      R(2)=-1E10
      R(3)=300.7
      R(4)=-300.7
      R(5)=40000.
      R(6)=1E20
      R(7)=-1E20
      R(8)=0
      R(8)=R(8)/R(8)
      R(9)=1/(R(1)-R(1))
      R(10)=2.9999
      R(11)=-2.9999
      R(12)=128
      DO 10 J=1,12
      D(J)=R(J)
      I1=R(J)
      I2=R(J)
      I4=R(J)
      I8=R(J)
      PRINT *,R(J),I1,I2,I4,I8
      I1=D(J)
      I2=D(J)
      I4=D(J)
      I8=D(J)
      PRINT *,D(J),I1,I2,I4,I8
 10   CONTINUE
      I8=2_8**40+300
      I1=I8
      I2=I8
      I4=I8
      R(1)=I8
      PRINT *,I1,I2,I4,I8,R(1)
      I4=5
      L=I4
      PRINT *,L
      I4=L
      PRINT *,I4
      I4=4
      L=I4
      PRINT *,L
      I4=L
      PRINT *,I4
      I4=256
      L1=I4
      PRINT *,L1
      I4=L1
      PRINT *,I4
      I4=2
      L=I4
      IF (L) PRINT *,'yes'
      IF (.NOT.L) PRINT *,'not yes'
      IF (L.EQV..TRUE.) PRINT *,'eqv'
      IF (L.AND..TRUE.) PRINT *,'and'
      IF (L.OR..FALSE.) PRINT *,'or'
      IF (L.NEQV..FALSE.) PRINT *,'neqv'
      I4=L
      PRINT *,I4,L,.NOT.L,L.EQV..TRUE.
      I4=(L.AND..TRUE.)
      PRINT *,I4
      I4=.NOT.L
      PRINT *,I4
      L=.TRUE.
      I4=L
      PRINT *,I4
      END
